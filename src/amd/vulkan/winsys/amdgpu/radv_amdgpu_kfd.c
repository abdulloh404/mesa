#include "radv_amdgpu_kfd.h"

#include "util/os_time.h"
#include "util/u_math.h"
#include "util/u_thread.h"
#include "util/simple_mtx.h"
#include "util/u_dl.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/kfd_ioctl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#define RADV_KFD_SLOTS      1024
#define RADV_KFD_PACKETS    65536
#define RADV_KFD_SLOT_BYTES 4096

struct radv_kfd_allocation {
   void *cpu;
   uint64_t handle;
   uint64_t size;
   amdgpu_va_handle va_handle;
   bool mapped;
};

struct radv_kfd_signal {
   int64_t kind;
   volatile int64_t value;
   uint64_t reserved[6];
};

struct radv_kfd_slot {
   struct radv_kfd_signal signal;
   volatile uint32_t ready;
   volatile uint32_t retired;
   uint32_t reserved[14];
   uint32_t bridge[32];
   uint32_t ib[(RADV_KFD_SLOT_BYTES - 256) / 4];
};

struct radv_amdgpu_kfd {
   ac_drm_device *dev;
   int fd;
   uint32_t gpu_id;
   uint32_t queue_id;
   bool created;
   bool worker_created;
   bool stop_worker;
   thrd_t worker;
   struct radv_kfd_allocation ring;
   struct radv_kfd_allocation metadata;
   struct radv_kfd_allocation cwsr;
   struct radv_kfd_allocation eop;
   struct radv_kfd_allocation scratch_shader;
   struct radv_kfd_allocation submissions;
   void *doorbell_map;
   volatile uint64_t *doorbell;
   uint64_t write_index;
   uint64_t submission_index;
   unsigned pending_packets;
   uint32_t packet_headers[RADV_KFD_PACKETS];
};

struct radv_kfd_node {
   uint32_t gpu_id;
   uint32_t cwsr_size;
   uint32_t ctl_stack_size;
   uint32_t num_xcc;
   uint32_t simd_count;
   uint32_t simd_per_cu;
   uint32_t array_count;
   uint32_t simd_arrays_per_engine;
   uint32_t max_waves_per_simd;
};

struct radv_kfd_vm {
   ac_drm_device *dev;
   struct radv_kfd_vm *next;
};

static simple_mtx_t radv_kfd_vm_mutex = SIMPLE_MTX_INITIALIZER;
static struct radv_kfd_vm *radv_kfd_vms;
static struct util_dl_library *radv_kfd_library;

static bool
radv_kfd_pin_vm(ac_drm_device *dev)
{
   simple_mtx_lock(&radv_kfd_vm_mutex);
   if (!radv_kfd_library) {
      char *path = util_dl_get_path_from_proc(radv_kfd_pin_vm);
      if (path) {
         radv_kfd_library = util_dl_open(path);
         free(path);
      }
      if (!radv_kfd_library) {
         simple_mtx_unlock(&radv_kfd_vm_mutex);
         return false;
      }
   }
   for (struct radv_kfd_vm *vm = radv_kfd_vms; vm; vm = vm->next) {
      if (ac_drm_device_get_cookie(vm->dev) == ac_drm_device_get_cookie(dev)) {
         simple_mtx_unlock(&radv_kfd_vm_mutex);
         return true;
      }
   }
   struct radv_kfd_vm *vm = calloc(1, sizeof(*vm));
   uint32_t major, minor;
   if (!vm || ac_drm_device_initialize(ac_drm_device_get_fd(dev), false, &major, &minor, &vm->dev)) {
      free(vm);
      simple_mtx_unlock(&radv_kfd_vm_mutex);
      return false;
   }
   vm->next = radv_kfd_vms;
   radv_kfd_vms = vm;
   simple_mtx_unlock(&radv_kfd_vm_mutex);
   return true;
}

static bool
radv_kfd_find_node(int fd, struct radv_kfd_node *node)
{
   struct stat stat;
   if (fstat(fd, &stat))
      return false;
   DIR *dir = opendir("/sys/class/kfd/kfd/topology/nodes");
   if (!dir)
      return false;
   struct dirent *entry;
   bool found = false;
   while ((entry = readdir(dir))) {
      char path[512], key[128];
      unsigned long long value;
      snprintf(path, sizeof(path), "/sys/class/kfd/kfd/topology/nodes/%s/properties", entry->d_name);
      FILE *file = fopen(path, "r");
      if (!file)
         continue;
      uint32_t render_minor = 0;
      memset(node, 0, sizeof(*node));
      while (fscanf(file, "%127s %llu", key, &value) == 2) {
         if (!strcmp(key, "drm_render_minor"))
            render_minor = value;
         else if (!strcmp(key, "cwsr_size"))
            node->cwsr_size = value;
         else if (!strcmp(key, "ctl_stack_size"))
            node->ctl_stack_size = value;
         else if (!strcmp(key, "num_xcc"))
            node->num_xcc = value;
         else if (!strcmp(key, "simd_count"))
            node->simd_count = value;
         else if (!strcmp(key, "simd_per_cu"))
            node->simd_per_cu = value;
         else if (!strcmp(key, "array_count"))
            node->array_count = value;
         else if (!strcmp(key, "simd_arrays_per_engine"))
            node->simd_arrays_per_engine = value;
         else if (!strcmp(key, "max_waves_per_simd"))
            node->max_waves_per_simd = value;
      }
      fclose(file);
      if (render_minor != minor(stat.st_rdev))
         continue;
      snprintf(path, sizeof(path), "/sys/class/kfd/kfd/topology/nodes/%s/gpu_id", entry->d_name);
      file = fopen(path, "r");
      if (file) {
         found = fscanf(file, "%u", &node->gpu_id) == 1;
         fclose(file);
      }
      break;
   }
   closedir(dir);
   return found && node->gpu_id && node->num_xcc && node->simd_per_cu && node->simd_arrays_per_engine &&
          node->cwsr_size && node->ctl_stack_size;
}

unsigned
radv_amdgpu_kfd_num_xcc(ac_drm_device *dev)
{
   struct radv_kfd_node node;
   return radv_kfd_find_node(ac_drm_device_get_fd(dev), &node) ? node.num_xcc : 1;
}

static bool
radv_kfd_allocate(struct radv_amdgpu_kfd *queue, struct radv_kfd_allocation *allocation, uint64_t size)
{
   allocation->size = size;
   allocation->cpu = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
   if (allocation->cpu == MAP_FAILED) {
      allocation->cpu = NULL;
      return false;
   }
   uint64_t va;
   if (ac_drm_va_range_alloc(queue->dev, amdgpu_gpu_va_range_general, size, 4096, (uintptr_t)allocation->cpu, &va,
                             &allocation->va_handle, 0))
      return false;
   if (va != (uintptr_t)allocation->cpu)
      return false;
   struct kfd_ioctl_alloc_memory_of_gpu_args args = {
      .va_addr = va,
      .size = size,
      .gpu_id = queue->gpu_id,
      .flags = KFD_IOC_ALLOC_MEM_FLAGS_GTT | KFD_IOC_ALLOC_MEM_FLAGS_WRITABLE | KFD_IOC_ALLOC_MEM_FLAGS_EXECUTABLE |
               KFD_IOC_ALLOC_MEM_FLAGS_COHERENT | KFD_IOC_ALLOC_MEM_FLAGS_UNCACHED,
   };
   if (ioctl(queue->fd, AMDKFD_IOC_ALLOC_MEMORY_OF_GPU, &args))
      return false;
   allocation->handle = args.handle;
   if (mmap(allocation->cpu, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, ac_drm_device_get_fd(queue->dev),
            args.mmap_offset) == MAP_FAILED)
      return false;
   struct kfd_ioctl_map_memory_to_gpu_args map = {
      .handle = args.handle,
      .device_ids_array_ptr = (uintptr_t)&queue->gpu_id,
      .n_devices = 1,
   };
   if (ioctl(queue->fd, AMDKFD_IOC_MAP_MEMORY_TO_GPU, &map))
      return false;
   allocation->mapped = true;
   memset(allocation->cpu, 0, size);
   return true;
}

static void
radv_kfd_free(struct radv_amdgpu_kfd *queue, struct radv_kfd_allocation *allocation)
{
   if (allocation->mapped) {
      struct kfd_ioctl_unmap_memory_from_gpu_args unmap = {
         .handle = allocation->handle,
         .device_ids_array_ptr = (uintptr_t)&queue->gpu_id,
         .n_devices = 1,
      };
      ioctl(queue->fd, AMDKFD_IOC_UNMAP_MEMORY_FROM_GPU, &unmap);
   }
   if (allocation->handle) {
      struct kfd_ioctl_free_memory_of_gpu_args args = {.handle = allocation->handle};
      ioctl(queue->fd, AMDKFD_IOC_FREE_MEMORY_OF_GPU, &args);
   }
   if (allocation->cpu)
      munmap(allocation->cpu, allocation->size);
   if (allocation->va_handle)
      ac_drm_va_range_free(allocation->va_handle);
}

static int
radv_kfd_worker(void *data)
{
   struct radv_amdgpu_kfd *queue = data;
   volatile int64_t *error = (void *)((char *)queue->metadata.cpu + 520);
   volatile uint32_t *metadata = queue->metadata.cpu;
   while (!__atomic_load_n(&queue->stop_worker, __ATOMIC_ACQUIRE)) {
      uint64_t read_index = *(volatile uint64_t *)((char *)queue->metadata.cpu + 128);
      volatile uint32_t *packet = (uint32_t *)queue->ring.cpu + (read_index % RADV_KFD_PACKETS) * 16;
      if (__atomic_load_n(error, __ATOMIC_ACQUIRE) == 1 && metadata[44] >= packet[6] && metadata[35]) {
         __sync_synchronize();
         __atomic_store_n(error, 0, __ATOMIC_RELEASE);
         __sync_synchronize();
      }
      os_time_sleep(100);
   }
   return 0;
}

void
radv_amdgpu_kfd_destroy(struct radv_amdgpu_kfd *queue)
{
   if (!queue)
      return;
   if (queue->worker_created) {
      __atomic_store_n(&queue->stop_worker, true, __ATOMIC_RELEASE);
      thrd_join(queue->worker, NULL);
   }
   if (queue->created) {
      struct kfd_ioctl_destroy_queue_args args = {.queue_id = queue->queue_id};
      ioctl(queue->fd, AMDKFD_IOC_DESTROY_QUEUE, &args);
   }
   if (queue->doorbell_map)
      munmap(queue->doorbell_map, 8192);
   radv_kfd_free(queue, &queue->submissions);
   radv_kfd_free(queue, &queue->cwsr);
   radv_kfd_free(queue, &queue->eop);
   radv_kfd_free(queue, &queue->scratch_shader);
   radv_kfd_free(queue, &queue->metadata);
   radv_kfd_free(queue, &queue->ring);
   if (queue->fd >= 0)
      close(queue->fd);
   free(queue);
}

struct radv_amdgpu_kfd *
radv_amdgpu_kfd_create(ac_drm_device *dev)
{
   struct radv_kfd_node node;
   int drm_fd = ac_drm_device_get_fd(dev);
   if (!radv_kfd_find_node(drm_fd, &node))
      return NULL;
   struct radv_amdgpu_kfd *queue = calloc(1, sizeof(*queue));
   if (!queue)
      return NULL;
   queue->dev = dev;
   queue->gpu_id = node.gpu_id;
   queue->fd = open("/dev/kfd", O_RDWR | O_CLOEXEC);
   if (queue->fd < 0)
      goto fail;
   struct kfd_ioctl_acquire_vm_args vm = {.drm_fd = drm_fd, .gpu_id = node.gpu_id};
   if (ioctl(queue->fd, AMDKFD_IOC_ACQUIRE_VM, &vm))
      goto fail;
   if (!radv_kfd_pin_vm(dev))
      goto fail;

   uint32_t cu_per_xcc = node.simd_count / node.simd_per_cu / node.num_xcc;
   uint32_t waves = MIN2(cu_per_xcc * 40, node.array_count / node.simd_arrays_per_engine * 512);
   uint64_t cwsr_size = align64((node.cwsr_size + align(waves * 32, 64)) * (uint64_t)node.num_xcc, 4096);
   if (!radv_kfd_allocate(queue, &queue->ring, RADV_KFD_PACKETS * 64) ||
       !radv_kfd_allocate(queue, &queue->metadata, 4096) || !radv_kfd_allocate(queue, &queue->eop, 4096) ||
       !radv_kfd_allocate(queue, &queue->scratch_shader, 4096) || !radv_kfd_allocate(queue, &queue->cwsr, cwsr_size) ||
       !radv_kfd_allocate(queue, &queue->submissions, RADV_KFD_SLOTS * RADV_KFD_SLOT_BYTES))
      goto fail;

   uint32_t *descriptor = queue->scratch_shader.cpu;
   descriptor[1] = 1;
   descriptor[4] = 256;
   descriptor[12] = 0x00af0000;
   descriptor[13] = 1;
   descriptor[64] = 0xbf810000;
   uint32_t *ring = queue->ring.cpu;
   for (unsigned i = 0; i < RADV_KFD_PACKETS; i++)
      ring[i * 16] = 1;
   for (unsigned i = 0; i < RADV_KFD_SLOTS; i++) {
      struct radv_kfd_slot *slot = (struct radv_kfd_slot *)queue->submissions.cpu + i;
      slot->retired = 1;
   }
   uint32_t *metadata = queue->metadata.cpu;
   uint64_t *metadata64 = queue->metadata.cpu;
   metadata[1] = 1;
   metadata64[1] = (uintptr_t)ring;
   metadata[6] = RADV_KFD_PACKETS;
   metadata[18] = 0x10000;
   metadata[19] = 0x20000;
   metadata[20] = node.simd_count / node.simd_per_cu - 1;
   metadata[21] = node.max_waves_per_simd * node.simd_per_cu - 1;
   metadata[34] = 128;
   metadata[45] = 2;
   struct radv_kfd_signal *inactive = (void *)((char *)queue->metadata.cpu + 512);
   inactive->kind = 1;
   metadata64[24] = (uintptr_t)inactive;

   struct kfd_ioctl_create_queue_args args = {
      .ring_base_address = (uintptr_t)ring,
      .ring_size = RADV_KFD_PACKETS * 64,
      .read_pointer_address = (uintptr_t)metadata + 128,
      .write_pointer_address = (uintptr_t)metadata + 56,
      .gpu_id = node.gpu_id,
      .queue_type = KFD_IOC_QUEUE_TYPE_COMPUTE_AQL,
      .eop_buffer_address = (uintptr_t)queue->eop.cpu,
      .eop_buffer_size = 4096,
      .queue_percentage = 100,
      .queue_priority = 7,
      .ctx_save_restore_address = (uintptr_t)queue->cwsr.cpu,
      .ctx_save_restore_size = node.cwsr_size,
      .ctl_stack_size = node.ctl_stack_size,
   };
   if (ioctl(queue->fd, AMDKFD_IOC_CREATE_QUEUE, &args))
      goto fail;
   queue->created = true;
   queue->queue_id = args.queue_id;
   queue->doorbell_map =
      mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, queue->fd, args.doorbell_offset & ~8191ull);
   if (queue->doorbell_map == MAP_FAILED) {
      queue->doorbell_map = NULL;
      goto fail;
   }
   queue->doorbell = (void *)((char *)queue->doorbell_map + (args.doorbell_offset & 8191));
   return queue;
fail:
   fprintf(stderr, "radv: KFD queue creation failed: %s\n", strerror(errno));
   radv_amdgpu_kfd_destroy(queue);
   return NULL;
}

static unsigned
radv_kfd_write(uint32_t *dst, uint64_t address, uint32_t value)
{
   dst[0] = 0xc0033700;
   dst[1] = 0x00100500;
   dst[2] = address;
   dst[3] = address >> 32;
   dst[4] = value;
   return 5;
}

static unsigned
radv_kfd_wait(uint32_t *dst, uint64_t address, uint32_t value)
{
   dst[0] = 0xc0053c00;
   dst[1] = 0x13;
   dst[2] = address;
   dst[3] = address >> 32;
   dst[4] = value;
   dst[5] = UINT32_MAX;
   dst[6] = 4;
   return 7;
}

static void
radv_kfd_packet(struct radv_amdgpu_kfd *queue, unsigned index, uint64_t address, uint32_t size, uint64_t signal)
{
   queue->packet_headers[index] = 0x00010100 | (!index ? 0x400 : 0) | (signal ? 0x1000 : 0);
   uint32_t *packet = (uint32_t *)queue->ring.cpu + ((queue->write_index + index) % RADV_KFD_PACKETS) * 16;
   memset(packet + 1, 0, 60);
   packet[1] = 0xc0023f00;
   packet[2] = address;
   packet[3] = address >> 32;
   packet[4] = size | (1 << 23);
   packet[5] = 10;
   packet[14] = signal;
   packet[15] = signal >> 32;
}

bool
radv_amdgpu_kfd_prepare(struct radv_amdgpu_kfd *queue, unsigned count, const uint64_t *addresses, const uint32_t *sizes,
                        const uint32_t *const *cpu, uint64_t *bridge_va, uint32_t *bridge_dw)
{
   struct radv_kfd_slot *slot =
      (struct radv_kfd_slot *)queue->submissions.cpu + queue->submission_index % RADV_KFD_SLOTS;
   uint64_t segment_addresses[RADV_KFD_PACKETS / 2];
   uint32_t segment_sizes[RADV_KFD_PACKETS / 2];
   unsigned segments = 0;
   int scratch_segment = -1;
   uint64_t scratch_va = 0;
   uint32_t tmpring = 0;
   uint32_t program_hi = 0;
   for (unsigned i = 0; i < count; i++) {
      if (sizes[i] && !cpu[i])
         return false;
      unsigned begin = 0;
      for (unsigned dw = 0; dw < sizes[i];) {
         uint32_t header = cpu[i][dw];
         unsigned words = header == 0xffff1000 ? 1 : ((header >> 16) & 0x3fff) + 2;
         if ((header >> 30) != 3 || dw + words > sizes[i])
            return false;
         unsigned opcode = (header >> 8) & 0xff;
         if (opcode == 0x76 && words >= 3) {
            unsigned reg = 0xb000 + cpu[i][dw + 1] * 4;
            if (reg == 0xb840 && words >= 4) {
               scratch_va = ((uint64_t)(cpu[i][dw + 3] & 0xff) << 40) | ((uint64_t)cpu[i][dw + 2] << 8);
               scratch_segment = segments;
            }
            if (reg == 0xb834)
               program_hi = cpu[i][dw + 2];
            if (reg == 0xb860)
               tmpring = cpu[i][dw + 2];
         }
         dw += words;
         if (opcode == 0x15 || opcode == 0x16 || dw == sizes[i]) {
            if (segments >= (RADV_KFD_PACKETS - 1) / 2)
               return false;
            segment_addresses[segments] = addresses[i] + begin * 4;
            segment_sizes[segments++] = dw - begin;
            begin = dw;
         }
      }
   }
   queue->pending_packets = segments * 2 + 1 + 2 * (scratch_segment >= 0);
   if (queue->pending_packets > RADV_KFD_PACKETS)
      return false;
   uint64_t deadline = os_time_get_absolute_timeout(10000000000ull);
   volatile uint64_t *rptr = (void *)((char *)queue->metadata.cpu + 128);
   while (!slot->retired || queue->write_index + queue->pending_packets - *rptr > RADV_KFD_PACKETS) {
      if (os_time_get_nano() >= deadline)
         return false;
      os_time_sleep(100);
   }
   slot->signal.kind = 1;
   slot->signal.value = 1;
   slot->ready = 0;
   slot->retired = 0;

   unsigned dw = radv_kfd_write(slot->bridge, (uintptr_t)&slot->ready, 1);
   dw += radv_kfd_wait(slot->bridge + dw, (uintptr_t)&slot->signal.value, 0);
   dw += radv_kfd_write(slot->bridge + dw, (uintptr_t)&slot->retired, 1);
   slot->bridge[dw++] = 0xffff1000;
   while (dw % 8)
      slot->bridge[dw++] = 0xffff1000;
   *bridge_va = (uintptr_t)slot->bridge;
   *bridge_dw = dw;

   dw = radv_kfd_wait(slot->ib, (uintptr_t)&slot->ready, 1);
   slot->ib[dw++] = 0xc0017602;
   slot->ib[dw++] = (0xb89c - 0xb000) / 4;
   slot->ib[dw++] = 1;
   radv_kfd_packet(queue, 0, (uintptr_t)slot->ib, dw, segments ? 0 : (uintptr_t)&slot->signal);
   slot->ib[dw++] = 0xc0004602;
   slot->ib[dw++] = 0x407;
   slot->ib[dw++] = 0xc0055802;
   slot->ib[dw++] = 0x08c40000;
   slot->ib[dw++] = UINT32_MAX;
   slot->ib[dw++] = 0xff;
   slot->ib[dw++] = 0;
   slot->ib[dw++] = 0;
   slot->ib[dw++] = 10;
   unsigned flush_dw = dw;
   if (scratch_segment >= 0) {
      uint32_t waves = tmpring & 0xfff;
      uint32_t wave_bytes = ((tmpring >> 12) & 0x1fff) * 1024;
      uint64_t metadata = (uintptr_t)queue->metadata.cpu;
      dw += radv_kfd_write(slot->ib + dw, metadata + 140, tmpring);
      dw += radv_kfd_write(slot->ib + dw, metadata + 144, scratch_va);
      dw += radv_kfd_write(slot->ib + dw, metadata + 148, ((scratch_va >> 32) & 0xffff) | 0x80000000);
      dw += radv_kfd_write(slot->ib + dw, metadata + 152, waves * wave_bytes);
      dw += radv_kfd_write(slot->ib + dw, metadata + 156, 0x00e8fac);
      dw += radv_kfd_write(slot->ib + dw, metadata + 160, scratch_va);
      dw += radv_kfd_write(slot->ib + dw, metadata + 164, scratch_va >> 32);
      dw += radv_kfd_write(slot->ib + dw, metadata + 176, wave_bytes / 64);
   }
   if (scratch_segment >= 0 && !queue->worker_created) {
      if (u_thread_create(&queue->worker, radv_kfd_worker, queue) != thrd_success) {
         slot->retired = 1;
         return false;
      }
      queue->worker_created = true;
   }
   unsigned restore_offset = dw;
   slot->ib[dw++] = 0xc0017602;
   slot->ib[dw++] = (0xb834 - 0xb000) / 4;
   slot->ib[dw++] = program_hi;
   unsigned packet_index = 1;
   for (unsigned i = 0; i < segments; i++) {
      radv_kfd_packet(queue, packet_index++, segment_addresses[i], segment_sizes[i], 0);
      radv_kfd_packet(queue, packet_index++, (uintptr_t)(slot->ib + 7),
                      (i == scratch_segment ? restore_offset : flush_dw) - 7,
                      i == segments - 1 && i != scratch_segment ? (uintptr_t)&slot->signal : 0);
      if (i == scratch_segment) {
         uint32_t *packet = (uint32_t *)queue->ring.cpu + ((queue->write_index + packet_index) % RADV_KFD_PACKETS) * 16;
         memset(packet + 1, 0, 60);
         packet[1] = 0x00010001;
         packet[2] = 1;
         packet[3] = packet[4] = packet[5] = 1;
         packet[6] = ((tmpring >> 12) & 0x1fff) * 16;
         uint64_t descriptor = (uintptr_t)queue->scratch_shader.cpu;
         packet[8] = descriptor;
         packet[9] = descriptor >> 32;
         queue->packet_headers[packet_index++] = 0x00011502;
         radv_kfd_packet(queue, packet_index++, (uintptr_t)(slot->ib + restore_offset), dw - restore_offset,
                         i == segments - 1 ? (uintptr_t)&slot->signal : 0);
      }
   }
   return true;
}

void
radv_amdgpu_kfd_commit(struct radv_amdgpu_kfd *queue)
{
   volatile uint64_t *wptr = (void *)((char *)queue->metadata.cpu + 56);
   __sync_synchronize();
   __atomic_store_n(wptr, queue->write_index + queue->pending_packets, __ATOMIC_RELEASE);
   for (unsigned i = 0; i < queue->pending_packets; i++) {
      uint32_t *packet = (uint32_t *)queue->ring.cpu + ((queue->write_index + i) % RADV_KFD_PACKETS) * 16;
      __atomic_store_n(packet, queue->packet_headers[i], __ATOMIC_RELEASE);
   }
   __sync_synchronize();
   queue->write_index += queue->pending_packets;
   __atomic_store_n(queue->doorbell, queue->write_index - 1, __ATOMIC_RELEASE);
   queue->submission_index++;
}

void
radv_amdgpu_kfd_abort(struct radv_amdgpu_kfd *queue)
{
   struct radv_kfd_slot *slot =
      (struct radv_kfd_slot *)queue->submissions.cpu + queue->submission_index % RADV_KFD_SLOTS;
   slot->retired = 1;
}
