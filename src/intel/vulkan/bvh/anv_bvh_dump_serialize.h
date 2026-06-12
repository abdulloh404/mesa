#include <inttypes.h>
#include <stdio.h>
#include "anv_private.h"

#ifndef ANV_BVH_DUMP_SERIALIZE_H
#define ANV_BVH_DUMP_SERIALIZE_H

void
anv_bvh_dumpset_serialize(FILE *out,
                          struct anv_bvh_dump *dumpset,
                          uint64_t count);

void
anv_bvh_dumpset_deserialize(FILE *in,
                            struct anv_bvh_dump **dumpset,
                            uint64_t *count);

void
anv_bvh_dump_serialize(FILE *out,
                       struct anv_bvh_dump *dump);

void
anv_bvh_dump_deserialize(FILE *in,
                         struct anv_bvh_dump *dump);

void
anv_bvh_dumpset_deserialize_mem(
   void *in, struct anv_bvh_dump **dumpset,
   uint64_t *count);

void
anv_bvh_dump_deserialize_mem(void **in,
                             struct anv_bvh_dump *dump);
#endif