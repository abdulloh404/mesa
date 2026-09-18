/*
 * Copyright (c) 2026 Tomeu Vizoso <tomeu@tomeuvizoso.net>
 * SPDX-License-Identifier: MIT
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <executorch/runtime/backend/interface.h>
#include <executorch/runtime/core/error.h>
#include <executorch/runtime/core/evalue.h>
#include <executorch/runtime/core/result.h>
#include <executorch/runtime/executor/pte_data_map.h>

#include "torx_backend.h"

namespace executorch {
namespace backends {

using executorch::ET_RUNTIME_NAMESPACE::Backend;
using executorch::ET_RUNTIME_NAMESPACE::BackendExecutionContext;
using executorch::ET_RUNTIME_NAMESPACE::BackendInitContext;
using executorch::ET_RUNTIME_NAMESPACE::CompileSpec;
using executorch::ET_RUNTIME_NAMESPACE::DelegateHandle;
using executorch::ET_RUNTIME_NAMESPACE::NamedDataMap;
using executorch::runtime::ArrayRef;
using executorch::runtime::Error;
using executorch::runtime::EValue;
using executorch::runtime::FreeableBuffer;
using executorch::runtime::Result;
using executorch::runtime::Span;

class TorxBackend final
    : public ::executorch::ET_RUNTIME_NAMESPACE::BackendInterface {
 private:
   mutable struct torx_backend *torx_backend = nullptr;

   static constexpr unsigned MAX_IO_TENSORS = 16;

   struct ExecutionHandle {
      struct pipe_ml_subgraph *subgraph = nullptr;
      unsigned num_inputs = 0;
      unsigned num_outputs = 0;
      unsigned input_tensor_idxs[MAX_IO_TENSORS];
      unsigned output_tensor_idxs[MAX_IO_TENSORS];
   };

   bool ensure_backend() const
   {
      if (torx_backend)
         return true;

      torx_backend = torx_backend_create();
      if (!torx_backend) {
         fprintf(stderr, "Failed to create TorxBackend\n");
         return false;
      }

      return true;
   }

 public:
   /*
    * Intentionally leak torx_backend in the static destructor.  This object
    * lives in a file-scope anonymous namespace, so its destructor runs during
    * process/library teardown.  At that point the DRM file descriptors that
    * the pipe_screen holds may already be closed, and calling
    * screen->destroy() triggers "Bad file descriptor" warnings from
    * os_same_file_description.  Per-delegate resources are already freed in
    * destroy() during normal ExecuTorch runtime shutdown.
    */
   ~TorxBackend() = default;

   TorxBackend() = default;

   bool is_available() const override
   {
      return ensure_backend();
   }

   Result<DelegateHandle *> init(
      BackendInitContext &context,
      FreeableBuffer *processed,
      ArrayRef<CompileSpec> compile_specs) const override
   {
      if (!ensure_backend())
         return Error::InvalidState;

      runtime::MemoryAllocator *allocator = context.get_runtime_allocator();
      const NamedDataMap *named_data_map = context.get_named_data_map();
      Result<FreeableBuffer> buffer = named_data_map->get_data("torx_device_id");
      if (!buffer.ok()) {
         fprintf(stderr, "TorxBackend: Missing torx_device_id in NamedDataMap\n");
         return Error::InvalidProgram;
      }

      char *torx_device_id = (char *)malloc(buffer.get().size() + 1);
      strncpy(torx_device_id, static_cast<const char *>(buffer.get().data()), buffer.get().size());
      torx_device_id[buffer.get().size()] = '\0';
      if (strcmp(torx_device_id, torx_backend->ml_dev->id) != 0) {
         fprintf(stderr, "TorxBackend: Mismatched device id, expected %s got %s\n",
                 torx_backend->ml_dev->id, torx_device_id);
         free(torx_device_id);
         return Error::InvalidProgram;
      }
      free(torx_device_id);

      ExecutionHandle *handle = allocator->allocateInstance<ExecutionHandle>();
      if (handle == nullptr) {
         return Error::MemoryAllocationFailed;
      }

      handle->subgraph = torx_backend->context->ml_subgraph_deserialize(
         torx_backend->context, (const uint8_t *)processed->data(), processed->size());

      processed->Free();

      if (!handle->subgraph) {
         fprintf(stderr, "TorxBackend: Failed to deserialize subgraph\n");
         return Error::InvalidProgram;
      }

      /* Read I/O tensor index map written by the Python frontend. */
      Result<FreeableBuffer> io_buf = named_data_map->get_data("torx_io_map");
      if (!io_buf.ok()) {
         fprintf(stderr, "TorxBackend: Missing torx_io_map in NamedDataMap\n");
         return Error::InvalidProgram;
      }
      const uint32_t *io_data = static_cast<const uint32_t *>(io_buf.get().data());
      handle->num_inputs = io_data[0];
      handle->num_outputs = io_data[1];
      if (handle->num_inputs > MAX_IO_TENSORS ||
          handle->num_outputs > MAX_IO_TENSORS) {
         fprintf(stderr, "TorxBackend: too many I/O tensors (%u in, %u out)\n",
                 handle->num_inputs, handle->num_outputs);
         return Error::InvalidProgram;
      }
      for (unsigned i = 0; i < handle->num_inputs; i++)
         handle->input_tensor_idxs[i] = io_data[2 + i];
      for (unsigned i = 0; i < handle->num_outputs; i++)
         handle->output_tensor_idxs[i] = io_data[2 + handle->num_inputs + i];

      return handle;
   }

   static bool is_unsigned_type(executorch::aten::ScalarType st)
   {
      return (st == executorch::aten::ScalarType::Byte ||
              st == executorch::aten::ScalarType::QUInt8 ||
              st == executorch::aten::ScalarType::QUInt4x2 ||
              st == executorch::aten::ScalarType::QUInt2x4 ||
              st == executorch::aten::ScalarType::UInt16 ||
              st == executorch::aten::ScalarType::UInt32 ||
              st == executorch::aten::ScalarType::UInt64);
   }

   /* Transpose a 4-D tensor between NCHW and NHWC layouts (byte-wise). */
   static void transpose_nchw_nhwc(int8_t *dst, const int8_t *src,
                                   ssize_t N, ssize_t C, ssize_t H, ssize_t W,
                                   bool to_nhwc)
   {
      for (ssize_t n = 0; n < N; n++)
         for (ssize_t c = 0; c < C; c++)
            for (ssize_t h = 0; h < H; h++)
               for (ssize_t w = 0; w < W; w++) {
                  ssize_t nchw = ((n * C + c) * H + h) * W + w;
                  ssize_t nhwc = ((n * H + h) * W + w) * C + c;
                  if (to_nhwc)
                     dst[nhwc] = src[nchw];
                  else
                     dst[nchw] = src[nhwc];
               }
   }

   Error execute(
      BackendExecutionContext &context,
      DelegateHandle *handle,
      Span<EValue *> args) const override
   {
      auto ehandle = static_cast<ExecutionHandle *>(handle);

      /* TODO: In the future, tensors should carry information about their
       * memory layout so the backend can avoid these explicit transposes.
       */

      /* --- Prepare and transpose inputs (NCHW -> NHWC) --- */
      unsigned input_idxs[MAX_IO_TENSORS];
      void    *input_data[MAX_IO_TENSORS];
      bool     input_signed[MAX_IO_TENSORS];
      void    *in_nhwc_bufs[MAX_IO_TENSORS];

      for (unsigned i = 0; i < ehandle->num_inputs; i++) {
         auto &t = args[i]->toTensor();
         if (t.dim() != 4) {
            fprintf(stderr, "TorxBackend: expected 4-D input tensor, got %zd-D\n",
                    (ssize_t)t.dim());
            for (unsigned j = 0; j < i; j++)
               free(in_nhwc_bufs[j]);
            return Error::InvalidArgument;
         }

         input_idxs[i] = ehandle->input_tensor_idxs[i];
         input_signed[i] = !is_unsigned_type(t.scalar_type());

         ssize_t N = t.sizes()[0], C = t.sizes()[1];
         ssize_t H = t.sizes()[2], W = t.sizes()[3];
         auto *nhwc = static_cast<int8_t *>(malloc(N * C * H * W));
         transpose_nchw_nhwc(nhwc, static_cast<const int8_t *>(t.data_ptr()),
                             N, C, H, W, true);
         in_nhwc_bufs[i] = nhwc;
         input_data[i] = nhwc;
      }

      torx_backend->context->ml_subgraph_invoke(
         torx_backend->context, ehandle->subgraph,
         ehandle->num_inputs, input_idxs, input_data, input_signed);

      for (unsigned i = 0; i < ehandle->num_inputs; i++)
         free(in_nhwc_bufs[i]);

      /* --- Read and transpose outputs (NHWC -> NCHW) --- */
      unsigned output_idxs[MAX_IO_TENSORS];
      void    *output_data[MAX_IO_TENSORS];
      bool     output_signed[MAX_IO_TENSORS];
      void    *out_nhwc_bufs[MAX_IO_TENSORS];

      for (unsigned i = 0; i < ehandle->num_outputs; i++) {
         auto &t = args[ehandle->num_inputs + i]->toTensor();
         if (t.dim() != 4) {
            fprintf(stderr, "TorxBackend: expected 4-D output tensor, got %zd-D\n",
                    (ssize_t)t.dim());
            return Error::InvalidArgument;
         }

         output_idxs[i] = ehandle->output_tensor_idxs[i];
         output_signed[i] = !is_unsigned_type(t.scalar_type());

         ssize_t N = t.sizes()[0], C = t.sizes()[1];
         ssize_t H = t.sizes()[2], W = t.sizes()[3];
         out_nhwc_bufs[i] = malloc(N * C * H * W);
         output_data[i] = out_nhwc_bufs[i];
      }

      torx_backend->context->ml_subgraph_read_output(
         torx_backend->context, ehandle->subgraph,
         ehandle->num_outputs, output_idxs, output_data, output_signed);

      for (unsigned i = 0; i < ehandle->num_outputs; i++) {
         auto &t = args[ehandle->num_inputs + i]->toTensor();
         ssize_t N = t.sizes()[0], C = t.sizes()[1];
         ssize_t H = t.sizes()[2], W = t.sizes()[3];
         transpose_nchw_nhwc(static_cast<int8_t *>(t.mutable_data_ptr()),
                             static_cast<const int8_t *>(out_nhwc_bufs[i]),
                             N, C, H, W, false);
         free(out_nhwc_bufs[i]);
      }

      return Error::Ok;
   }

   void destroy(DelegateHandle *handle) const override
   {
      auto ehandle = static_cast<ExecutionHandle *>(handle);
      if (ehandle && ehandle->subgraph && torx_backend && torx_backend->ml_dev)
         torx_backend->ml_dev->ml_subgraph_destroy(
            torx_backend->ml_dev, ehandle->subgraph);
   }
};

static bool
register_torx_backend(TorxBackend &cls)
{
   Backend backend{"TorxBackend", &cls};
   if (register_backend(backend) != Error::Ok) {
      fprintf(stderr, "Failed to register TorxBackend\n");
      return false;
   }

   return true;
}

namespace {

auto cls = TorxBackend();
bool success = register_torx_backend(cls);

} // namespace

} // namespace backends
} // namespace executorch
