COPYRIGHT = """\
/*
 * Copyright 2020 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sub license, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.
 * IN NO EVENT SHALL VMWARE AND/OR ITS SUPPLIERS BE LIABLE FOR
 * ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */
"""

import argparse
import os

from mako.template import Template

# Generates a table of the D3DKMT* thunks, loaded at runtime from gdi32.dll
# on Windows and libdxcore.so on WSL.  Entrypoints which can't be loaded are
# replaced by stubs returning STATUS_NOT_SUPPORTED.

TEMPLATE_H = Template(COPYRIGHT + """\
/* This file generated from ${filename}, don't edit directly. */

#ifndef VK_WDDM2_DISPATCH_TABLE_H
#define VK_WDDM2_DISPATCH_TABLE_H

#include <stdint.h>

#ifdef _WIN32

/* Keep winnt.h from defining the STATUS_* codes as DWORDs: they're defined
 * as NTSTATUS below.
 */
#define UMDF_USING_NTSTATUS
#include <windows.h>

/* NTSTATUS is a typedef, not a macro, in <winternl.h>, <bcrypt.h>,
 * <ntdef.h> and others, so it can't be tested with #ifndef.  Guard it with
 * _NTDEF_, like the SDK headers that don't include ntdef.h do (bcrypt.h,
 * NTSecAPI.h, wincred.h).  Headers that don't check _NTDEF_, e.g.
 * winternl.h, repeat the same typedef, which is allowed in C11 and C++.
 * Keep the SDK's annotation, or /analyze complains about inconsistent
 * annotations.
 */
#ifndef _NTDEF_
#ifdef _Return_type_success_
typedef _Return_type_success_(return >= 0) LONG NTSTATUS;
#else
typedef LONG NTSTATUS;
#endif
#endif

/* These are spelled exactly like in <ntstatus.h>, so that including it after
 * this file is a benign redefinition.
 */
#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS                   ((NTSTATUS)0x00000000L)
#endif
#ifndef STATUS_WAIT_0
#define STATUS_WAIT_0                    ((NTSTATUS)0x00000000L)
#endif
#ifndef STATUS_OBJECT_NAME_INVALID
#define STATUS_OBJECT_NAME_INVALID       ((NTSTATUS)0xC0000033L)
#endif
#ifndef STATUS_DEVICE_REMOVED
#define STATUS_DEVICE_REMOVED            ((NTSTATUS)0xC00002B6L)
#endif
#ifndef STATUS_INVALID_HANDLE
#define STATUS_INVALID_HANDLE            ((NTSTATUS)0xC0000008L)
#endif
#ifndef STATUS_ILLEGAL_INSTRUCTION
#define STATUS_ILLEGAL_INSTRUCTION       ((NTSTATUS)0xC000001DL)
#endif
#ifndef STATUS_NOT_IMPLEMENTED
#define STATUS_NOT_IMPLEMENTED           ((NTSTATUS)0xC0000002L)
#endif
#ifndef STATUS_PENDING
#define STATUS_PENDING                   ((NTSTATUS)0x00000103L)
#endif
#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED             ((NTSTATUS)0xC0000022L)
#endif
#ifndef STATUS_BUFFER_TOO_SMALL
#define STATUS_BUFFER_TOO_SMALL          ((NTSTATUS)0xC0000023L)
#endif
#ifndef STATUS_OBJECT_TYPE_MISMATCH
#define STATUS_OBJECT_TYPE_MISMATCH      ((NTSTATUS)0xC0000024L)
#endif
#ifndef STATUS_GRAPHICS_ALLOCATION_BUSY
#define STATUS_GRAPHICS_ALLOCATION_BUSY  ((NTSTATUS)0xC01E0102L)
#endif
#ifndef STATUS_NOT_SUPPORTED
#define STATUS_NOT_SUPPORTED             ((NTSTATUS)0xC00000BBL)
#endif
#ifndef STATUS_TIMEOUT
#define STATUS_TIMEOUT                   ((NTSTATUS)0x00000102L)
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER         ((NTSTATUS)0xC000000DL)
#endif
#ifndef STATUS_NO_MEMORY
#define STATUS_NO_MEMORY                 ((NTSTATUS)0xC0000017L)
#endif
#ifndef STATUS_OBJECT_NAME_COLLISION
#define STATUS_OBJECT_NAME_COLLISION     ((NTSTATUS)0xC0000035L)
#endif
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND     ((NTSTATUS)0xC0000034L)
#endif
#ifndef STATUS_UNSUCCESSFUL
#define STATUS_UNSUCCESSFUL              ((NTSTATUS)0xC0000001L)
#endif
/* Same definition as <winternl.h> and <ntdef.h> */
#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif
#else
#include <assert.h>
#include "wsl/winadapter.h"
#define MAKEWORD(a,b) ((WORD)(((BYTE)(a))|(((WORD)((BYTE)(b)))<<8)))
#endif

#include <d3dkmthk.h>
#include <stdio.h>
#include <vulkan/vulkan_core.h>

#if defined(_WIN32) && !defined(_NTDEF_)
/* d3dkmthk.h only forward-declares OBJECT_ATTRIBUTES, which
 * D3DKMTShareObjects() takes.  These are the same definitions as in
 * <winternl.h> and <ntdef.h>.
 */
typedef struct _UNICODE_STRING {
   USHORT Length;
   USHORT MaximumLength;
   PWSTR  Buffer;
} UNICODE_STRING, *PUNICODE_STRING;

typedef struct _OBJECT_ATTRIBUTES {
   ULONG           Length;
   HANDLE          RootDirectory;
   PUNICODE_STRING ObjectName;
   ULONG           Attributes;
   PVOID           SecurityDescriptor;
   PVOID           SecurityQualityOfService;
} OBJECT_ATTRIBUTES;

#ifndef OBJ_INHERIT
#define OBJ_INHERIT 0x00000002L
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct vk_wddm2_dispatch_table {
% for name, params in entrypoints:
   PFND3DKMT_${name.upper()} ${name};
% endfor
};

struct vk_wddm2_dispatch_table *
vk_wddm2_dispatch_table_get(void);

#define WDDM2_DISPATCH(FUNC) vk_wddm2_dispatch_table_get()->FUNC

#ifdef __cplusplus
}
#endif

#endif /* VK_WDDM2_DISPATCH_TABLE_H */
""")

TEMPLATE_C = Template(COPYRIGHT + """\
/* This file generated from ${filename}, don't edit directly. */

#include "vk_wddm2_dispatch_table.h"

#include "util/u_call_once.h"
#include "util/u_dl.h"

#ifdef _WIN32
#define D3DKMT_LIBNAME "gdi32"
#else
#define D3DKMT_LIBNAME "dxcore"
#endif

static struct vk_wddm2_dispatch_table table;

% for name, params in entrypoints:
static NTSTATUS
${name}_not_supported(${params})
{
   fprintf(stderr, "D3DKMT${name} is not supported\\n");
   return STATUS_NOT_SUPPORTED;
}

% endfor
static void
initialize_dispatch_table(void)
{
   struct util_dl_library *lib =
      util_dl_open(UTIL_DL_PREFIX D3DKMT_LIBNAME UTIL_DL_EXT);
   if (!lib)
      fprintf(stderr, "Failed to load " UTIL_DL_PREFIX D3DKMT_LIBNAME UTIL_DL_EXT "\\n");

% for name, params in entrypoints:
   table.${name} = lib ? (PFND3DKMT_${name.upper()})util_dl_get_proc_address(lib, "D3DKMT${name}") : NULL;
   if (table.${name} == NULL)
      table.${name} = ${name}_not_supported;
% endfor
}

struct vk_wddm2_dispatch_table *
vk_wddm2_dispatch_table_get(void)
{
   static util_once_flag flag = UTIL_ONCE_FLAG_INIT;
   util_call_once(&flag, initialize_dispatch_table);

   return &table;
}
""")

# (name, parameters) of each D3DKMT entrypoint.  None stands for the usual
# "CONST D3DKMT_<NAME> *" parameter.
ENTRYPOINTS = [
    ('QueryAdapterInfo', None),
    ('QueryStatistics', None),
    ('QueryVideoMemoryInfo', 'D3DKMT_QUERYVIDEOMEMORYINFO *arg'),
    ('QueryClockCalibration', 'D3DKMT_QUERYCLOCKCALIBRATION *arg'),
    ('OpenAdapterFromLuid', 'D3DKMT_OPENADAPTERFROMLUID *arg'),
    ('CloseAdapter', None),
    ('CreateDevice', 'D3DKMT_CREATEDEVICE *arg'),
    ('DestroyDevice', None),
    ('GetDeviceState', 'D3DKMT_GETDEVICESTATE *arg'),
    ('CreatePagingQueue', 'D3DKMT_CREATEPAGINGQUEUE *arg'),
    ('DestroyPagingQueue', 'D3DDDI_DESTROYPAGINGQUEUE *arg'),
    ('CreateContextVirtual', 'D3DKMT_CREATECONTEXTVIRTUAL *arg'),
    ('DestroyContext', None),
    ('CreateHwQueue', 'D3DKMT_CREATEHWQUEUE *arg'),
    ('DestroyHwQueue', None),
    ('SubmitCommand', None),
    ('SubmitCommandToHwQueue', None),
    ('CreateAllocation2', 'D3DKMT_CREATEALLOCATION *arg'),
    ('DestroyAllocation2', None),
    ('ReserveGpuVirtualAddress', 'D3DDDI_RESERVEGPUVIRTUALADDRESS *arg'),
    ('UpdateGpuVirtualAddress', None),
    ('MapGpuVirtualAddress', 'D3DDDI_MAPGPUVIRTUALADDRESS *arg'),
    ('FreeGpuVirtualAddress', None),
    ('MakeResident', 'D3DDDI_MAKERESIDENT *arg'),
    ('ShareObjects', 'UINT arg1, CONST D3DKMT_HANDLE *arg2, '
                     'POBJECT_ATTRIBUTES arg3, DWORD arg4, HANDLE *arg5'),
    ('QueryResourceInfoFromNtHandle', 'D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE *arg'),
    ('OpenResourceFromNtHandle', 'D3DKMT_OPENRESOURCEFROMNTHANDLE *arg'),
    ('Lock2', 'D3DKMT_LOCK2 *arg'),
    ('Unlock2', None),
    ('CreateSynchronizationObject2', 'D3DKMT_CREATESYNCHRONIZATIONOBJECT2 *arg'),
    ('DestroySynchronizationObject', None),
    ('OpenSyncObjectFromNtHandle2', 'D3DKMT_OPENSYNCOBJECTFROMNTHANDLE2 *arg'),
    ('WaitForSynchronizationObjectFromCpu', None),
    ('WaitForSynchronizationObjectFromGpu', None),
    ('SubmitWaitForSyncObjectsToHwQueue', None),
    ('SubmitSignalSyncObjectsToHwQueue', None),
    ('SignalSynchronizationObjectFromCpu', None),
    ('SignalSynchronizationObjectFromGpu2', None),
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--out-c', help='Output C file.')
    parser.add_argument('--out-h', help='Output H file.')
    args = parser.parse_args()

    entrypoints = [(name, params or f'CONST D3DKMT_{name.upper()} *arg')
                   for name, params in ENTRYPOINTS]

    try:
        if args.out_h:
            with open(args.out_h, 'w', encoding='utf-8') as f:
                f.write(TEMPLATE_H.render(entrypoints=entrypoints,
                                          filename=os.path.basename(__file__)))
        if args.out_c:
            with open(args.out_c, 'w', encoding='utf-8') as f:
                f.write(TEMPLATE_C.render(entrypoints=entrypoints,
                                          filename=os.path.basename(__file__)))
    except Exception:
        # In the event there's an error, this imports some helpers from mako
        # to print a useful stack trace and prints it, then exits with
        # status 1.
        import sys
        from mako import exceptions
        print(exceptions.text_error_template().render(), file=sys.stderr)
        sys.exit(1)


if __name__ == '__main__':
    main()
