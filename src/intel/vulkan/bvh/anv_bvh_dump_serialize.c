#include "anv_bvh_dump_serialize.h"
#include <stdio.h>
#include "anv_private.h"

#define WRITEFIELD(file, dump, f)                          \
   fwrite(&dump->f, 1, sizeof(dump->f), file)
#define READFIELD(file, dump, f)                           \
   (void)(fread(&dump->f, 1, sizeof(dump->f), file))
#define READFIELD_MEM(mem, dump, field)                    \
   memcpy(&dump->field, mem, sizeof(dump->field));         \
                                                           \
   mem += sizeof(dump->field)

#define SERIALIZED_DUMP_HEADER_SIZE                        \
   (sizeof(struct anv_bvh_dump) - sizeof(struct anv_bo *))

void
anv_bvh_dumpset_serialize(FILE *out,
                          struct anv_bvh_dump *dumpset,
                          uint64_t count)
{
   fprintf(out, "BVHDUMPS");
   fwrite(&count, sizeof(uint64_t), 1, out);
   for (size_t i = 0; i < count; i++) {
      anv_bvh_dump_serialize(out, dumpset + i);
   }
}

void
anv_bvh_dumpset_deserialize(FILE *in,
                            struct anv_bvh_dump **dumpset,
                            uint64_t *count)
{
   char header[9] = {0};
   (void)fread(header, 8, 1, in);
   assert(strcmp(header, "BVHDUMPS") == 0);
   (void)fread(count, sizeof(uint64_t), 1, in);
   *dumpset = malloc(sizeof(struct anv_bvh_dump) * *count);
   for (size_t i = 0; i < *count; i++) {
      anv_bvh_dump_deserialize(in, &(*dumpset)[i]);
   }
}

void
anv_bvh_dump_serialize(FILE *out, struct anv_bvh_dump *dump)
{
   /* write various dump fields */
   WRITEFIELD(out, dump, device_addr);
   WRITEFIELD(out, dump, bvh_id);
   WRITEFIELD(out, dump, dump_size);
   WRITEFIELD(out, dump, geometry_type);
   WRITEFIELD(out, dump, dump_type);
   WRITEFIELD(out, dump, primitive_count);

   assert(dump->bo->map);
   fwrite(dump->bo->map, dump->dump_size, 1, out);
}

void
anv_bvh_dump_deserialize(FILE *in,
                         struct anv_bvh_dump *dump)
{
   READFIELD(in, dump, device_addr);
   READFIELD(in, dump, bvh_id);
   READFIELD(in, dump, dump_size);
   READFIELD(in, dump, geometry_type);
   READFIELD(in, dump, dump_type);
   READFIELD(in, dump, primitive_count);

   struct anv_bo *bo = malloc(sizeof(struct anv_bo));
   dump->bo = bo;
   bo->map = malloc(dump->dump_size);
   (void)fread(bo->map, dump->dump_size, 1, in);
}

void
anv_bvh_dumpset_deserialize_mem(
   void *in, struct anv_bvh_dump **dumpset, uint64_t *count)
{
   char header[9] = {0};
   memcpy(header, in, 8);
   assert(strcmp(header, "BVHDUMPS") == 0);
   memcpy(count, in + 8, sizeof(uint64_t));
   *dumpset = malloc(sizeof(struct anv_bvh_dump) * *count);
   void *curr = in + 8 + sizeof(uint64_t);
   for (size_t i = 0; i < *count; i++) {
      anv_bvh_dump_deserialize_mem(&curr, &(*dumpset)[i]);
   }
}

void
anv_bvh_dump_deserialize_mem(void **in,
                             struct anv_bvh_dump *dump)
{
   READFIELD_MEM(*in, dump, device_addr);
   READFIELD_MEM(*in, dump, bvh_id);
   READFIELD_MEM(*in, dump, dump_size);
   READFIELD_MEM(*in, dump, geometry_type);
   READFIELD_MEM(*in, dump, dump_type);
   READFIELD_MEM(*in, dump, primitive_count);

   struct anv_bo *bo = malloc(sizeof(struct anv_bo));
   dump->bo = bo;
   bo->map = malloc(dump->dump_size);
   memcpy(bo->map, *in, dump->dump_size);
   *in += dump->dump_size;
}
