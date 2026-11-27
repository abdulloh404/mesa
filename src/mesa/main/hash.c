/*
 * Mesa 3-D graphics library
 *
 * Copyright (C) 1999-2006  Brian Paul   All Rights Reserved.
 * Copyright (C) 2024 Advanced Micro Devices, Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 * OTHER DEALINGS IN THE SOFTWARE.
 */

/**
 * \file hash.c
 * Generic hash table.
 *
 * Used for display lists, texture objects, vertex/fragment programs,
 * buffer objects, etc.  The hash functions are thread-safe.
 *
 * \note key=0 is illegal.
 *
 * \author Brian Paul
 */

#include "errors.h"
#include "util/glheader.h"
#include "hash.h"
#include "util/hash_table.h"
#include "util/u_memory.h"

/**
 * Initialize a hash table.
 */
void
_mesa_InitHashTable(struct _mesa_HashTable *table)
{
   memset(table, 0, sizeof(*table));
   util_sparse_array_init(&table->array, sizeof(void*), 1024);
   util_idalloc_sparse_init(&table->id_alloc);
   /* Mark ID = 0 as used, so that we don't return it. */
   util_idalloc_sparse_reserve(&table->id_alloc, 0);
   simple_mtx_init(&table->Mutex, mtx_plain);
   simple_mtx_init(&table->IdMutex, mtx_plain);
}

/**
 * Delete a hash table.
 * Frees each entry on the hash table and then the hash table structure itself.
 * Note that the caller should have already traversed the table and deleted
 * the objects in the table (i.e. We don't free the entries' data pointer).
 *
 * Invoke the given callback function for each table entry if not NULL.
 *
 * \param table the hash table to delete.
 * \param table  the hash table to delete
 * \param free_callback  the callback function
 * \param userData  arbitrary pointer to pass along to the callback
 *                  (this is typically a struct gl_context pointer)
 */
void
_mesa_DeinitHashTable(struct _mesa_HashTable *table,
                      void (*free_callback)(void *data, void *userData),
                      void *userData)
{
   if (free_callback) {
      util_idalloc_sparse_foreach_no_zero_safe(&table->id_alloc, id) {
         free_callback(*(void**)util_sparse_array_get(&table->array, id),
                       userData);
      }
   }

   util_idalloc_sparse_fini(&table->id_alloc);
   util_sparse_array_finish(&table->array);
   simple_mtx_destroy(&table->Mutex);
   simple_mtx_destroy(&table->IdMutex);
}

/**
 * Insert a key/pointer pair into the hash table without locking the mutex.
 * If an entry with this key already exists we'll replace the existing entry.
 *
 * The hash table mutex must be locked manually by calling
 * _mesa_HashLockMutex() before calling this function.
 *
 * \param table the hash table.
 * \param key the key (not zero).
 * \param data pointer to user data.
 */
void
_mesa_HashInsertLocked(struct _mesa_HashTable *table, GLuint key, void *data)
{
   assert(key);

   /* Reserve the id before writing the entry. A concurrent id allocation that
    * writes a placeholder entry could otherwise take the id in between and
    * overwrite the new entry.
    */
   simple_mtx_lock(&table->IdMutex);
   util_idalloc_sparse_reserve(&table->id_alloc, key);
   simple_mtx_unlock(&table->IdMutex);

   *(void**)util_sparse_array_get(&table->array, key) = data;
}

/**
 * Insert a key/pointer pair into the hash table.
 * If an entry with this key already exists we'll replace the existing entry.
 *
 * \param table the hash table.
 * \param key the key (not zero).
 * \param data pointer to user data.
 */
void
_mesa_HashInsert(struct _mesa_HashTable *table, GLuint key, void *data)
{
   _mesa_HashLockMutex(table);
   _mesa_HashInsertLocked(table, key, data);
   _mesa_HashUnlockMutex(table);
}

/**
 * Remove an entry from the hash table.
 * 
 * \param table the hash table.
 * \param key key of entry to remove.
 *
 * While holding the hash table's lock, searches the entry with the matching
 * key and unlinks it.
 */
void
_mesa_HashRemoveLocked(struct _mesa_HashTable *table, GLuint key)
{
   assert(key);
   *(void**)util_sparse_array_get(&table->array, key) = NULL;

   simple_mtx_lock(&table->IdMutex);
   util_idalloc_sparse_free(&table->id_alloc, key);
   simple_mtx_unlock(&table->IdMutex);
}

void
_mesa_HashRemove(struct _mesa_HashTable *table, GLuint key)
{
   _mesa_HashLockMutex(table);
   _mesa_HashRemoveLocked(table, key);
   _mesa_HashUnlockMutex(table);
}

/**
 * Walk over all entries in a hash table, calling callback function for each.
 * \param table  the hash table to walk
 * \param callback  the callback function
 * \param userData  arbitrary pointer to pass along to the callback
 *                  (this is typically a struct gl_context pointer)
 */
void
_mesa_HashWalkLocked(struct _mesa_HashTable *table,
                     void (*callback)(void *data, void *userData),
                     void *userData)
{
   assert(callback);

   /* IdMutex can't be held across the callbacks, which may remove entries,
    * so read the id bitmap one word at a time under it.
    */
   struct util_idalloc_sparse *ids = &table->id_alloc;
   const uint32_t ids_per_segment = UTIL_IDALLOC_MAX_IDS_PER_SEGMENT(ids);

   for (uint32_t s = 0; s < ARRAY_SIZE(ids->segment); s++) {
      const struct util_idalloc *seg = &ids->segment[s];

      for (uint32_t i = 0;; i++) {
         simple_mtx_lock(&table->IdMutex);
         uint32_t mask = 0;
         bool done = i >= seg->num_set_elements;
         if (!done)
            mask = seg->data[i] & (s == 0 && i == 0 ? ~0x1 : ~0);
         simple_mtx_unlock(&table->IdMutex);
         if (done)
            break;

         u_foreach_bit(bit, mask) {
            uint32_t id = s * ids_per_segment + i * 32 + bit;

            simple_mtx_lock(&table->IdMutex);
            bool set = util_idalloc_sparse_is_set(ids, id);
            simple_mtx_unlock(&table->IdMutex);
            if (set)
               callback(*(void**)util_sparse_array_get(&table->array, id),
                        userData);
         }
      }
   }
}

void
_mesa_HashWalk(struct _mesa_HashTable *table,
               void (*callback)(void *data, void *userData),
               void *userData)
{
   _mesa_HashLockMutex(table);
   _mesa_HashWalkLocked(table, callback, userData);
   _mesa_HashUnlockMutex(table);
}

/**
 * Find a block of adjacent unused hash keys.
 * 
 * \param table the hash table.
 * \param numKeys number of keys needed.
 * 
 * \return Starting key of a free block
 */
GLuint
_mesa_HashFindFreeKeyBlock(struct _mesa_HashTable *table, GLuint numKeys)
{
   simple_mtx_lock(&table->IdMutex);
   GLuint first = util_idalloc_sparse_alloc_range(&table->id_alloc, numKeys);
   simple_mtx_unlock(&table->IdMutex);

   return first;
}

bool
_mesa_HashFindFreeKeys(struct _mesa_HashTable *table, GLuint* keys, GLuint numKeys)
{
   simple_mtx_lock(&table->IdMutex);
   for (int i = 0; i < numKeys; i++)
      keys[i] = util_idalloc_sparse_alloc(&table->id_alloc);
   simple_mtx_unlock(&table->IdMutex);

   return true;
}

/**
 * Allocate keys and point their entries at data without taking the hash
 * table mutex, so it doesn't wait for a thread that holds it for long.
 */
void
_mesa_HashAllocKeysWithData(struct _mesa_HashTable *table, GLuint *keys,
                            GLuint numKeys, void *data)
{
   simple_mtx_lock(&table->IdMutex);
   for (int i = 0; i < numKeys; i++) {
      keys[i] = util_idalloc_sparse_alloc(&table->id_alloc);
      *(void**)util_sparse_array_get(&table->array, keys[i]) = data;
   }
   simple_mtx_unlock(&table->IdMutex);
}

/**
 * Reserve a key that nobody generated, like a key that is used for the first
 * time, so that it isn't allocated until it is freed. An entry that is already
 * set is left alone.
 */
void
_mesa_HashReserveKeyIfFree(struct _mesa_HashTable *table, GLuint key,
                           void *data)
{
   assert(key);

   simple_mtx_lock(&table->IdMutex);
   if (!util_idalloc_sparse_is_set(&table->id_alloc, key)) {
      void **entry = util_sparse_array_get(&table->array, key);

      if (!*entry)
         *entry = data;
      util_idalloc_sparse_reserve(&table->id_alloc, key);
   }
   simple_mtx_unlock(&table->IdMutex);
}
