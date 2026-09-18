r"""Wrapper for p_state.h

Generated with:
/home/tomeu/.local/bin/ctypesgen -Ibuild/src/ -Iinclude -Isrc -Isrc/gallium/include/ -ltorx src/gallium/include/pipe/p_state.h src/gallium/include/pipe/p_context.h src/gallium/targets/torx/torx_device.h -DUTIL_ARCH_LITTLE_ENDIAN=1 -DUTIL_ARCH_BIG_ENDIAN=0 --cpp=gcc -E -std=c11 --allow-gnu-c -Dbool=uint8_t -D__signed__= -D__uint128_t=unsigned long long -o src/gallium/frontends/torx/gallium.py

Do not modify this file.
"""

__docformat__ = "restructuredtext"

# Begin preamble for Python

import ctypes
import sys
from ctypes import *  # noqa: F401, F403

_int_types = (ctypes.c_int16, ctypes.c_int32)
if hasattr(ctypes, "c_int64"):
    # Some builds of ctypes apparently do not have ctypes.c_int64
    # defined; it's a pretty good bet that these builds do not
    # have 64-bit pointers.
    _int_types += (ctypes.c_int64,)
for t in _int_types:
    if ctypes.sizeof(t) == ctypes.sizeof(ctypes.c_size_t):
        c_ptrdiff_t = t
del t
del _int_types



class UserString:
    def __init__(self, seq):
        if isinstance(seq, bytes):
            self.data = seq
        elif isinstance(seq, UserString):
            self.data = seq.data[:]
        else:
            self.data = str(seq).encode()

    def __bytes__(self):
        return self.data

    def __str__(self):
        return self.data.decode()

    def __repr__(self):
        return repr(self.data)

    def __int__(self):
        return int(self.data.decode())

    def __long__(self):
        return int(self.data.decode())

    def __float__(self):
        return float(self.data.decode())

    def __complex__(self):
        return complex(self.data.decode())

    def __hash__(self):
        return hash(self.data)

    def __le__(self, string):
        if isinstance(string, UserString):
            return self.data <= string.data
        else:
            return self.data <= string

    def __lt__(self, string):
        if isinstance(string, UserString):
            return self.data < string.data
        else:
            return self.data < string

    def __ge__(self, string):
        if isinstance(string, UserString):
            return self.data >= string.data
        else:
            return self.data >= string

    def __gt__(self, string):
        if isinstance(string, UserString):
            return self.data > string.data
        else:
            return self.data > string

    def __eq__(self, string):
        if isinstance(string, UserString):
            return self.data == string.data
        else:
            return self.data == string

    def __ne__(self, string):
        if isinstance(string, UserString):
            return self.data != string.data
        else:
            return self.data != string

    def __contains__(self, char):
        return char in self.data

    def __len__(self):
        return len(self.data)

    def __getitem__(self, index):
        return self.__class__(self.data[index])

    def __getslice__(self, start, end):
        start = max(start, 0)
        end = max(end, 0)
        return self.__class__(self.data[start:end])

    def __add__(self, other):
        if isinstance(other, UserString):
            return self.__class__(self.data + other.data)
        elif isinstance(other, bytes):
            return self.__class__(self.data + other)
        else:
            return self.__class__(self.data + str(other).encode())

    def __radd__(self, other):
        if isinstance(other, bytes):
            return self.__class__(other + self.data)
        else:
            return self.__class__(str(other).encode() + self.data)

    def __mul__(self, n):
        return self.__class__(self.data * n)

    __rmul__ = __mul__

    def __mod__(self, args):
        return self.__class__(self.data % args)

    # the following methods are defined in alphabetical order:
    def capitalize(self):
        return self.__class__(self.data.capitalize())

    def center(self, width, *args):
        return self.__class__(self.data.center(width, *args))

    def count(self, sub, start=0, end=sys.maxsize):
        return self.data.count(sub, start, end)

    def decode(self, encoding=None, errors=None):  # XXX improve this?
        if encoding:
            if errors:
                return self.__class__(self.data.decode(encoding, errors))
            else:
                return self.__class__(self.data.decode(encoding))
        else:
            return self.__class__(self.data.decode())

    def encode(self, encoding=None, errors=None):  # XXX improve this?
        if encoding:
            if errors:
                return self.__class__(self.data.encode(encoding, errors))
            else:
                return self.__class__(self.data.encode(encoding))
        else:
            return self.__class__(self.data.encode())

    def endswith(self, suffix, start=0, end=sys.maxsize):
        return self.data.endswith(suffix, start, end)

    def expandtabs(self, tabsize=8):
        return self.__class__(self.data.expandtabs(tabsize))

    def find(self, sub, start=0, end=sys.maxsize):
        return self.data.find(sub, start, end)

    def index(self, sub, start=0, end=sys.maxsize):
        return self.data.index(sub, start, end)

    def isalpha(self):
        return self.data.isalpha()

    def isalnum(self):
        return self.data.isalnum()

    def isdecimal(self):
        return self.data.isdecimal()

    def isdigit(self):
        return self.data.isdigit()

    def islower(self):
        return self.data.islower()

    def isnumeric(self):
        return self.data.isnumeric()

    def isspace(self):
        return self.data.isspace()

    def istitle(self):
        return self.data.istitle()

    def isupper(self):
        return self.data.isupper()

    def join(self, seq):
        return self.data.join(seq)

    def ljust(self, width, *args):
        return self.__class__(self.data.ljust(width, *args))

    def lower(self):
        return self.__class__(self.data.lower())

    def lstrip(self, chars=None):
        return self.__class__(self.data.lstrip(chars))

    def partition(self, sep):
        return self.data.partition(sep)

    def replace(self, old, new, maxsplit=-1):
        return self.__class__(self.data.replace(old, new, maxsplit))

    def rfind(self, sub, start=0, end=sys.maxsize):
        return self.data.rfind(sub, start, end)

    def rindex(self, sub, start=0, end=sys.maxsize):
        return self.data.rindex(sub, start, end)

    def rjust(self, width, *args):
        return self.__class__(self.data.rjust(width, *args))

    def rpartition(self, sep):
        return self.data.rpartition(sep)

    def rstrip(self, chars=None):
        return self.__class__(self.data.rstrip(chars))

    def split(self, sep=None, maxsplit=-1):
        return self.data.split(sep, maxsplit)

    def rsplit(self, sep=None, maxsplit=-1):
        return self.data.rsplit(sep, maxsplit)

    def splitlines(self, keepends=0):
        return self.data.splitlines(keepends)

    def startswith(self, prefix, start=0, end=sys.maxsize):
        return self.data.startswith(prefix, start, end)

    def strip(self, chars=None):
        return self.__class__(self.data.strip(chars))

    def swapcase(self):
        return self.__class__(self.data.swapcase())

    def title(self):
        return self.__class__(self.data.title())

    def translate(self, *args):
        return self.__class__(self.data.translate(*args))

    def upper(self):
        return self.__class__(self.data.upper())

    def zfill(self, width):
        return self.__class__(self.data.zfill(width))


class MutableString(UserString):
    """mutable string objects

    Python strings are immutable objects.  This has the advantage, that
    strings may be used as dictionary keys.  If this property isn't needed
    and you insist on changing string values in place instead, you may cheat
    and use MutableString.

    But the purpose of this class is an educational one: to prevent
    people from inventing their own mutable string class derived
    from UserString and than forget thereby to remove (override) the
    __hash__ method inherited from UserString.  This would lead to
    errors that would be very hard to track down.

    A faster and better solution is to rewrite your program using lists."""

    def __init__(self, string=""):
        self.data = string

    def __hash__(self):
        raise TypeError("unhashable type (it is mutable)")

    def __setitem__(self, index, sub):
        if index < 0:
            index += len(self.data)
        if index < 0 or index >= len(self.data):
            raise IndexError
        self.data = self.data[:index] + sub + self.data[index + 1 :]

    def __delitem__(self, index):
        if index < 0:
            index += len(self.data)
        if index < 0 or index >= len(self.data):
            raise IndexError
        self.data = self.data[:index] + self.data[index + 1 :]

    def __setslice__(self, start, end, sub):
        start = max(start, 0)
        end = max(end, 0)
        if isinstance(sub, UserString):
            self.data = self.data[:start] + sub.data + self.data[end:]
        elif isinstance(sub, bytes):
            self.data = self.data[:start] + sub + self.data[end:]
        else:
            self.data = self.data[:start] + str(sub).encode() + self.data[end:]

    def __delslice__(self, start, end):
        start = max(start, 0)
        end = max(end, 0)
        self.data = self.data[:start] + self.data[end:]

    def immutable(self):
        return UserString(self.data)

    def __iadd__(self, other):
        if isinstance(other, UserString):
            self.data += other.data
        elif isinstance(other, bytes):
            self.data += other
        else:
            self.data += str(other).encode()
        return self

    def __imul__(self, n):
        self.data *= n
        return self


class String(MutableString, ctypes.Union):

    _fields_ = [("raw", ctypes.POINTER(ctypes.c_char)), ("data", ctypes.c_char_p)]

    def __init__(self, obj=b""):
        if isinstance(obj, (bytes, UserString)):
            self.data = bytes(obj)
        else:
            self.raw = obj

    def __len__(self):
        return self.data and len(self.data) or 0

    def from_param(cls, obj):
        # Convert None or 0
        if obj is None or obj == 0:
            return cls(ctypes.POINTER(ctypes.c_char)())

        # Convert from String
        elif isinstance(obj, String):
            return obj

        # Convert from bytes
        elif isinstance(obj, bytes):
            return cls(obj)

        # Convert from str
        elif isinstance(obj, str):
            return cls(obj.encode())

        # Convert from c_char_p
        elif isinstance(obj, ctypes.c_char_p):
            return obj

        # Convert from POINTER(ctypes.c_char)
        elif isinstance(obj, ctypes.POINTER(ctypes.c_char)):
            return obj

        # Convert from raw pointer
        elif isinstance(obj, int):
            return cls(ctypes.cast(obj, ctypes.POINTER(ctypes.c_char)))

        # Convert from ctypes.c_char array
        elif isinstance(obj, ctypes.c_char * len(obj)):
            return obj

        # Convert from object
        else:
            return String.from_param(obj._as_parameter_)

    from_param = classmethod(from_param)


def ReturnString(obj, func=None, arguments=None):
    return String.from_param(obj)


# As of ctypes 1.0, ctypes does not support custom error-checking
# functions on callbacks, nor does it support custom datatypes on
# callbacks, so we must ensure that all callbacks return
# primitive datatypes.
#
# Non-primitive return values wrapped with UNCHECKED won't be
# typechecked, and will be converted to ctypes.c_void_p.
def UNCHECKED(type):
    if hasattr(type, "_type_") and isinstance(type._type_, str) and type._type_ != "P":
        return type
    else:
        return ctypes.c_void_p


# ctypes doesn't have direct support for variadic functions, so we have to write
# our own wrapper class
class _variadic_function(object):
    def __init__(self, func, restype, argtypes, errcheck):
        self.func = func
        self.func.restype = restype
        self.argtypes = argtypes
        if errcheck:
            self.func.errcheck = errcheck

    def _as_parameter_(self):
        # So we can pass this variadic function as a function pointer
        return self.func

    def __call__(self, *args):
        fixed_args = []
        i = 0
        for argtype in self.argtypes:
            # Typecheck what we can
            fixed_args.append(argtype.from_param(args[i]))
            i += 1
        return self.func(*fixed_args + list(args[i:]))


def ord_if_char(value):
    """
    Simple helper used for casts to simple builtin types:  if the argument is a
    string type, it will be converted to it's ordinal value.

    This function will raise an exception if the argument is string with more
    than one characters.
    """
    return ord(value) if (isinstance(value, bytes) or isinstance(value, str)) else value

# End preamble

_libs = {}
_libdirs = []

# Begin loader

"""
Load libraries - appropriately for all our supported platforms
"""
# ----------------------------------------------------------------------------
# Copyright (c) 2008 David James
# Copyright (c) 2006-2008 Alex Holkner
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions
# are met:
#
#  * Redistributions of source code must retain the above copyright
#    notice, this list of conditions and the following disclaimer.
#  * Redistributions in binary form must reproduce the above copyright
#    notice, this list of conditions and the following disclaimer in
#    the documentation and/or other materials provided with the
#    distribution.
#  * Neither the name of pyglet nor the names of its
#    contributors may be used to endorse or promote products
#    derived from this software without specific prior written
#    permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
# LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
# FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
# COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
# INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
# BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
# LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
# CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
# LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
# ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
# POSSIBILITY OF SUCH DAMAGE.
# ----------------------------------------------------------------------------

import ctypes
import ctypes.util
import glob
import os.path
import platform
import re
import sys


def _environ_path(name):
    """Split an environment variable into a path-like list elements"""
    if name in os.environ:
        return os.environ[name].split(":")
    return []


class LibraryLoader:
    """
    A base class For loading of libraries ;-)
    Subclasses load libraries for specific platforms.
    """

    # library names formatted specifically for platforms
    name_formats = ["%s"]

    class Lookup:
        """Looking up calling conventions for a platform"""

        mode = ctypes.DEFAULT_MODE

        def __init__(self, path):
            super(LibraryLoader.Lookup, self).__init__()
            self.access = dict(cdecl=ctypes.CDLL(path, self.mode))

        def get(self, name, calling_convention="cdecl"):
            """Return the given name according to the selected calling convention"""
            if calling_convention not in self.access:
                raise LookupError(
                    "Unknown calling convention '{}' for function '{}'".format(
                        calling_convention, name
                    )
                )
            return getattr(self.access[calling_convention], name)

        def has(self, name, calling_convention="cdecl"):
            """Return True if this given calling convention finds the given 'name'"""
            if calling_convention not in self.access:
                return False
            return hasattr(self.access[calling_convention], name)

        def __getattr__(self, name):
            return getattr(self.access["cdecl"], name)

    def __init__(self):
        self.other_dirs = []

    def __call__(self, libname):
        """Given the name of a library, load it."""
        paths = self.getpaths(libname)

        for path in paths:
            # noinspection PyBroadException
            try:
                return self.Lookup(path)
            except Exception:  # pylint: disable=broad-except
                pass

        raise ImportError("Could not load %s." % libname)

    def getpaths(self, libname):
        """Return a list of paths where the library might be found."""
        if os.path.isabs(libname):
            yield libname
        else:
            # search through a prioritized series of locations for the library

            # we first search any specific directories identified by user
            for dir_i in self.other_dirs:
                for fmt in self.name_formats:
                    # dir_i should be absolute already
                    yield os.path.join(dir_i, fmt % libname)

            # check if this code is even stored in a physical file
            try:
                this_file = __file__
            except NameError:
                this_file = None

            # then we search the directory where the generated python interface is stored
            if this_file is not None:
                for fmt in self.name_formats:
                    yield os.path.abspath(os.path.join(os.path.dirname(__file__), fmt % libname))

            # now, use the ctypes tools to try to find the library
            for fmt in self.name_formats:
                path = ctypes.util.find_library(fmt % libname)
                if path:
                    yield path

            # then we search all paths identified as platform-specific lib paths
            for path in self.getplatformpaths(libname):
                yield path

            # Finally, we'll try the users current working directory
            for fmt in self.name_formats:
                yield os.path.abspath(os.path.join(os.path.curdir, fmt % libname))

    def getplatformpaths(self, _libname):  # pylint: disable=no-self-use
        """Return all the library paths available in this platform"""
        return []


# Darwin (Mac OS X)


class DarwinLibraryLoader(LibraryLoader):
    """Library loader for MacOS"""

    name_formats = [
        "lib%s.dylib",
        "lib%s.so",
        "lib%s.bundle",
        "%s.dylib",
        "%s.so",
        "%s.bundle",
        "%s",
    ]

    class Lookup(LibraryLoader.Lookup):
        """
        Looking up library files for this platform (Darwin aka MacOS)
        """

        # Darwin requires dlopen to be called with mode RTLD_GLOBAL instead
        # of the default RTLD_LOCAL.  Without this, you end up with
        # libraries not being loadable, resulting in "Symbol not found"
        # errors
        mode = ctypes.RTLD_GLOBAL

    def getplatformpaths(self, libname):
        if os.path.pathsep in libname:
            names = [libname]
        else:
            names = [fmt % libname for fmt in self.name_formats]

        for directory in self.getdirs(libname):
            for name in names:
                yield os.path.join(directory, name)

    @staticmethod
    def getdirs(libname):
        """Implements the dylib search as specified in Apple documentation:

        http://developer.apple.com/documentation/DeveloperTools/Conceptual/
            DynamicLibraries/Articles/DynamicLibraryUsageGuidelines.html

        Before commencing the standard search, the method first checks
        the bundle's ``Frameworks`` directory if the application is running
        within a bundle (OS X .app).
        """

        dyld_fallback_library_path = _environ_path("DYLD_FALLBACK_LIBRARY_PATH")
        if not dyld_fallback_library_path:
            dyld_fallback_library_path = [
                os.path.expanduser("~/lib"),
                "/usr/local/lib",
                "/usr/lib",
            ]

        dirs = []

        if "/" in libname:
            dirs.extend(_environ_path("DYLD_LIBRARY_PATH"))
        else:
            dirs.extend(_environ_path("LD_LIBRARY_PATH"))
            dirs.extend(_environ_path("DYLD_LIBRARY_PATH"))
            dirs.extend(_environ_path("LD_RUN_PATH"))

        if hasattr(sys, "frozen") and getattr(sys, "frozen") == "macosx_app":
            dirs.append(os.path.join(os.environ["RESOURCEPATH"], "..", "Frameworks"))

        dirs.extend(dyld_fallback_library_path)

        return dirs


# Posix


class PosixLibraryLoader(LibraryLoader):
    """Library loader for POSIX-like systems (including Linux)"""

    _ld_so_cache = None

    _include = re.compile(r"^\s*include\s+(?P<pattern>.*)")

    name_formats = ["lib%s.so", "%s.so", "%s"]

    class _Directories(dict):
        """Deal with directories"""

        def __init__(self):
            dict.__init__(self)
            self.order = 0

        def add(self, directory):
            """Add a directory to our current set of directories"""
            if len(directory) > 1:
                directory = directory.rstrip(os.path.sep)
            # only adds and updates order if exists and not already in set
            if not os.path.exists(directory):
                return
            order = self.setdefault(directory, self.order)
            if order == self.order:
                self.order += 1

        def extend(self, directories):
            """Add a list of directories to our set"""
            for a_dir in directories:
                self.add(a_dir)

        def ordered(self):
            """Sort the list of directories"""
            return (i[0] for i in sorted(self.items(), key=lambda d: d[1]))

    def _get_ld_so_conf_dirs(self, conf, dirs):
        """
        Recursive function to help parse all ld.so.conf files, including proper
        handling of the `include` directive.
        """

        try:
            with open(conf) as fileobj:
                for dirname in fileobj:
                    dirname = dirname.strip()
                    if not dirname:
                        continue

                    match = self._include.match(dirname)
                    if not match:
                        dirs.add(dirname)
                    else:
                        for dir2 in glob.glob(match.group("pattern")):
                            self._get_ld_so_conf_dirs(dir2, dirs)
        except IOError:
            pass

    def _create_ld_so_cache(self):
        # Recreate search path followed by ld.so.  This is going to be
        # slow to build, and incorrect (ld.so uses ld.so.cache, which may
        # not be up-to-date).  Used only as fallback for distros without
        # /sbin/ldconfig.
        #
        # We assume the DT_RPATH and DT_RUNPATH binary sections are omitted.

        directories = self._Directories()
        for name in (
            "LD_LIBRARY_PATH",
            "SHLIB_PATH",  # HP-UX
            "LIBPATH",  # OS/2, AIX
            "LIBRARY_PATH",  # BE/OS
        ):
            if name in os.environ:
                directories.extend(os.environ[name].split(os.pathsep))

        self._get_ld_so_conf_dirs("/etc/ld.so.conf", directories)

        bitage = platform.architecture()[0]

        unix_lib_dirs_list = []
        if bitage.startswith("64"):
            # prefer 64 bit if that is our arch
            unix_lib_dirs_list += ["/lib64", "/usr/lib64"]

        # must include standard libs, since those paths are also used by 64 bit
        # installs
        unix_lib_dirs_list += ["/lib", "/usr/lib"]
        if sys.platform.startswith("linux"):
            # Try and support multiarch work in Ubuntu
            # https://wiki.ubuntu.com/MultiarchSpec
            if bitage.startswith("32"):
                # Assume Intel/AMD x86 compat
                unix_lib_dirs_list += ["/lib/i386-linux-gnu", "/usr/lib/i386-linux-gnu"]
            elif bitage.startswith("64"):
                # Assume Intel/AMD x86 compatible
                unix_lib_dirs_list += [
                    "/lib/x86_64-linux-gnu",
                    "/usr/lib/x86_64-linux-gnu",
                ]
            else:
                # guess...
                unix_lib_dirs_list += glob.glob("/lib/*linux-gnu")
        directories.extend(unix_lib_dirs_list)

        cache = {}
        lib_re = re.compile(r"lib(.*)\.s[ol]")
        # ext_re = re.compile(r"\.s[ol]$")
        for our_dir in directories.ordered():
            try:
                for path in glob.glob("%s/*.s[ol]*" % our_dir):
                    file = os.path.basename(path)

                    # Index by filename
                    cache_i = cache.setdefault(file, set())
                    cache_i.add(path)

                    # Index by library name
                    match = lib_re.match(file)
                    if match:
                        library = match.group(1)
                        cache_i = cache.setdefault(library, set())
                        cache_i.add(path)
            except OSError:
                pass

        self._ld_so_cache = cache

    def getplatformpaths(self, libname):
        if self._ld_so_cache is None:
            self._create_ld_so_cache()

        result = self._ld_so_cache.get(libname, set())
        for i in result:
            # we iterate through all found paths for library, since we may have
            # actually found multiple architectures or other library types that
            # may not load
            yield i


# Windows


class WindowsLibraryLoader(LibraryLoader):
    """Library loader for Microsoft Windows"""

    name_formats = ["%s.dll", "lib%s.dll", "%slib.dll", "%s"]

    class Lookup(LibraryLoader.Lookup):
        """Lookup class for Windows libraries..."""

        def __init__(self, path):
            super(WindowsLibraryLoader.Lookup, self).__init__(path)
            self.access["stdcall"] = ctypes.windll.LoadLibrary(path)


# Platform switching

# If your value of sys.platform does not appear in this dict, please contact
# the Ctypesgen maintainers.

loaderclass = {
    "darwin": DarwinLibraryLoader,
    "cygwin": WindowsLibraryLoader,
    "win32": WindowsLibraryLoader,
    "msys": WindowsLibraryLoader,
}

load_library = loaderclass.get(sys.platform, PosixLibraryLoader)()


def add_library_search_dirs(other_dirs):
    """
    Add libraries to search paths.
    If library paths are relative, convert them to absolute with respect to this
    file's directory
    """
    for path in other_dirs:
        if not os.path.isabs(path):
            path = os.path.abspath(path)
        load_library.other_dirs.append(path)


del loaderclass

# End loader

add_library_search_dirs([])

# Begin libraries
_libs["torx"] = load_library("torx")

# 1 libraries
# End libraries

# No modules

__uint8_t = c_ubyte# /usr/include/bits/types.h: 38

__uint16_t = c_ushort# /usr/include/bits/types.h: 40

__uint32_t = c_uint# /usr/include/bits/types.h: 42

__uint64_t = c_ulong# /usr/include/bits/types.h: 45

__off_t = c_long# /usr/include/bits/types.h: 152

__off64_t = c_long# /usr/include/bits/types.h: 153

uint8_t = __uint8_t# /usr/include/bits/stdint-uintn.h: 24

uint16_t = __uint16_t# /usr/include/bits/stdint-uintn.h: 25

uint32_t = __uint32_t# /usr/include/bits/stdint-uintn.h: 26

uint64_t = __uint64_t# /usr/include/bits/stdint-uintn.h: 27

uintptr_t = c_ulong# /usr/include/stdint.h: 79

# /usr/include/bits/types/struct_FILE.h: 50
class struct__IO_FILE(Structure):
    pass

FILE = struct__IO_FILE# /usr/include/bits/types/FILE.h: 7

# /usr/include/bits/types/struct_FILE.h: 37
class struct__IO_marker(Structure):
    pass

# /usr/include/bits/types/struct_FILE.h: 38
class struct__IO_codecvt(Structure):
    pass

# /usr/include/bits/types/struct_FILE.h: 39
class struct__IO_wide_data(Structure):
    pass

_IO_lock_t = None# /usr/include/bits/types/struct_FILE.h: 44

struct__IO_FILE.__slots__ = [
    '_flags',
    '_IO_read_ptr',
    '_IO_read_end',
    '_IO_read_base',
    '_IO_write_base',
    '_IO_write_ptr',
    '_IO_write_end',
    '_IO_buf_base',
    '_IO_buf_end',
    '_IO_save_base',
    '_IO_backup_base',
    '_IO_save_end',
    '_markers',
    '_chain',
    '_fileno',
    '_flags2',
    '_short_backupbuf',
    '_old_offset',
    '_cur_column',
    '_vtable_offset',
    '_shortbuf',
    '_lock',
    '_offset',
    '_codecvt',
    '_wide_data',
    '_freeres_list',
    '_freeres_buf',
    '_prevchain',
    '_mode',
    '_unused2',
]
struct__IO_FILE._fields_ = [
    ('_flags', c_int),
    ('_IO_read_ptr', String),
    ('_IO_read_end', String),
    ('_IO_read_base', String),
    ('_IO_write_base', String),
    ('_IO_write_ptr', String),
    ('_IO_write_end', String),
    ('_IO_buf_base', String),
    ('_IO_buf_end', String),
    ('_IO_save_base', String),
    ('_IO_backup_base', String),
    ('_IO_save_end', String),
    ('_markers', POINTER(struct__IO_marker)),
    ('_chain', POINTER(struct__IO_FILE)),
    ('_fileno', c_int),
    ('_flags2', c_int, 24),
    ('_short_backupbuf', c_char * int(1)),
    ('_old_offset', __off_t),
    ('_cur_column', c_ushort),
    ('_vtable_offset', c_char),
    ('_shortbuf', c_char * int(1)),
    ('_lock', POINTER(_IO_lock_t)),
    ('_offset', __off64_t),
    ('_codecvt', POINTER(struct__IO_codecvt)),
    ('_wide_data', POINTER(struct__IO_wide_data)),
    ('_freeres_list', POINTER(struct__IO_FILE)),
    ('_freeres_buf', POINTER(None)),
    ('_prevchain', POINTER(POINTER(struct__IO_FILE))),
    ('_mode', c_int),
    ('_unused2', c_char * int(((15 * sizeof(c_int)) - (5 * sizeof(POINTER(None)))))),
]

enum_util_debug_type = c_int# src/util/u_debug.h: 63

# src/util/u_debug.h: 78
class struct_util_debug_callback(Structure):
    pass

struct_util_debug_callback.__slots__ = [
    'async',
    'debug_message',
    'data',
]
struct_util_debug_callback._fields_ = [
    ('async', c_bool),
    ('debug_message', CFUNCTYPE(UNCHECKED(None), POINTER(None), POINTER(c_uint), enum_util_debug_type, String, c_void_p)),
    ('data', POINTER(None)),
]

uint = c_uint# src/util/compiler.h: 116

enum_mesa_shader_stage = c_int# src/compiler/shader_enums.h: 74

mesa_shader_stage = enum_mesa_shader_stage# src/compiler/shader_enums.h: 74

enum_mesa_prim = c_int# src/compiler/shader_enums.h: 1329

enum_pipe_texture_target = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 104

enum_pipe_map_flags = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 187

enum_pipe_resource_usage = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 535

PIPE_STAT_QUERY_IA_VERTICES = 0# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_IA_PRIMITIVES = (PIPE_STAT_QUERY_IA_VERTICES + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_VS_INVOCATIONS = (PIPE_STAT_QUERY_IA_PRIMITIVES + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_GS_INVOCATIONS = (PIPE_STAT_QUERY_VS_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_GS_PRIMITIVES = (PIPE_STAT_QUERY_GS_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_C_INVOCATIONS = (PIPE_STAT_QUERY_GS_PRIMITIVES + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_C_PRIMITIVES = (PIPE_STAT_QUERY_C_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_PS_INVOCATIONS = (PIPE_STAT_QUERY_C_PRIMITIVES + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_HS_INVOCATIONS = (PIPE_STAT_QUERY_PS_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_DS_INVOCATIONS = (PIPE_STAT_QUERY_HS_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_CS_INVOCATIONS = (PIPE_STAT_QUERY_DS_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_TS_INVOCATIONS = (PIPE_STAT_QUERY_CS_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_MS_INVOCATIONS = (PIPE_STAT_QUERY_TS_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_MS_PRIMITIVES = (PIPE_STAT_QUERY_MS_INVOCATIONS + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

PIPE_STAT_QUERY_COUNT = (PIPE_STAT_QUERY_MS_PRIMITIVES + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 582

enum_pipe_render_cond_flag = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 603

enum_pipe_viewport_swizzle = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 621

enum_pipe_reset_status = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 635

enum_pipe_shader_ir = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 770

enum_pipe_context_param = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1200

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1215
class struct_pipe_query_data_so_statistics(Structure):
    pass

struct_pipe_query_data_so_statistics.__slots__ = [
    'num_primitives_written',
    'primitives_storage_needed',
]
struct_pipe_query_data_so_statistics._fields_ = [
    ('num_primitives_written', uint64_t),
    ('primitives_storage_needed', uint64_t),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1224
class struct_pipe_query_data_timestamp_disjoint(Structure):
    pass

struct_pipe_query_data_timestamp_disjoint.__slots__ = [
    'frequency',
    'disjoint',
]
struct_pipe_query_data_timestamp_disjoint._fields_ = [
    ('frequency', uint64_t),
    ('disjoint', c_bool),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1236
class struct_anon_17(Structure):
    pass

struct_anon_17.__slots__ = [
    'ia_vertices',
    'ia_primitives',
    'vs_invocations',
    'gs_invocations',
    'gs_primitives',
    'c_invocations',
    'c_primitives',
    'ps_invocations',
    'hs_invocations',
    'ds_invocations',
    'cs_invocations',
    'ts_invocations',
    'ms_invocations',
    'ms_primitives',
]
struct_anon_17._fields_ = [
    ('ia_vertices', uint64_t),
    ('ia_primitives', uint64_t),
    ('vs_invocations', uint64_t),
    ('gs_invocations', uint64_t),
    ('gs_primitives', uint64_t),
    ('c_invocations', uint64_t),
    ('c_primitives', uint64_t),
    ('ps_invocations', uint64_t),
    ('hs_invocations', uint64_t),
    ('ds_invocations', uint64_t),
    ('cs_invocations', uint64_t),
    ('ts_invocations', uint64_t),
    ('ms_invocations', uint64_t),
    ('ms_primitives', uint64_t),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1235
class union_anon_18(Union):
    pass

union_anon_18.__slots__ = [
    'unnamed_1',
    'counters',
]
union_anon_18._anonymous_ = [
    'unnamed_1',
]
union_anon_18._fields_ = [
    ('unnamed_1', struct_anon_17),
    ('counters', uint64_t * int(PIPE_STAT_QUERY_COUNT)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1233
class struct_pipe_query_data_pipeline_statistics(Structure):
    pass

struct_pipe_query_data_pipeline_statistics.__slots__ = [
    'unnamed_1',
]
struct_pipe_query_data_pipeline_statistics._anonymous_ = [
    'unnamed_1',
]
struct_pipe_query_data_pipeline_statistics._fields_ = [
    ('unnamed_1', union_anon_18),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1259
class union_pipe_numeric_type_union(Union):
    pass

union_pipe_numeric_type_union.__slots__ = [
    'u64',
    'u32',
    'f',
]
union_pipe_numeric_type_union._fields_ = [
    ('u64', uint64_t),
    ('u32', uint32_t),
    ('f', c_float),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1269
class union_pipe_query_result(Union):
    pass

union_pipe_query_result.__slots__ = [
    'b',
    'u64',
    'u32',
    'f',
    'so_statistics',
    'timestamp_disjoint',
    'pipeline_statistics',
    'batch',
]
union_pipe_query_result._fields_ = [
    ('b', c_bool),
    ('u64', uint64_t),
    ('u32', uint32_t),
    ('f', c_float),
    ('so_statistics', struct_pipe_query_data_so_statistics),
    ('timestamp_disjoint', struct_pipe_query_data_timestamp_disjoint),
    ('pipeline_statistics', struct_pipe_query_data_pipeline_statistics),
    ('batch', union_pipe_numeric_type_union * int(1)),
]

enum_pipe_query_value_type = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1309

enum_pipe_query_flags = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1317

enum_pipe_fd_type = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_defines.h: 1377

enum_pipe_format = c_int# build/src/util/format/u_format_gen.h: 40

# src/util/format/u_formats.h: 67
class union_pipe_color_union(Union):
    pass

union_pipe_color_union.__slots__ = [
    'f',
    'i',
    'ui',
]
union_pipe_color_union._fields_ = [
    ('f', c_float * int(4)),
    ('i', c_int * int(4)),
    ('ui', c_uint * int(4)),
]

# src/util/box.h: 10
class struct_pipe_box(Structure):
    pass

struct_pipe_box.__slots__ = [
    'x',
    'width',
    'y',
    'height',
    'z',
    'depth',
]
struct_pipe_box._fields_ = [
    ('x', c_int32),
    ('width', c_int32),
    ('y', c_int32),
    ('height', c_int32),
    ('z', c_int16),
    ('depth', c_int16),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 59
class struct_nir_shader(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 86
class struct_pipe_reference(Structure):
    pass

struct_pipe_reference.__slots__ = [
    'count',
]
struct_pipe_reference._fields_ = [
    ('count', c_int32),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 96
class struct_pipe_rasterizer_state(Structure):
    pass

struct_pipe_rasterizer_state.__slots__ = [
    'flatshade',
    'light_twoside',
    'clamp_vertex_color',
    'clamp_fragment_color',
    'front_ccw',
    'cull_face',
    'fill_front',
    'fill_back',
    'offset_point',
    'offset_line',
    'offset_tri',
    'scissor',
    'poly_smooth',
    'poly_stipple_enable',
    'point_smooth',
    'sprite_coord_mode',
    'point_quad_rasterization',
    'point_line_tri_clip',
    'point_size_per_vertex',
    'multisample',
    'no_ms_sample_mask_out',
    'force_persample_interp',
    'line_smooth',
    'line_stipple_enable',
    'line_last_pixel',
    'line_rectangular',
    'conservative_raster_mode',
    'flatshade_first',
    'half_pixel_center',
    'bottom_edge_rule',
    'subpixel_precision_x',
    'subpixel_precision_y',
    'rasterizer_discard',
    'rasterization_stream',
    'tile_raster_order_fixed',
    'tile_raster_order_increasing_x',
    'tile_raster_order_increasing_y',
    'depth_clip_near',
    'depth_clip_far',
    'depth_clamp',
    'clip_halfz',
    'offset_units_unscaled',
    'unclamped_fragment_depth_values',
    'clip_plane_enable',
    'representative_fragment_test',
    'line_stipple_factor',
    'line_stipple_pattern',
    'sprite_coord_enable',
    'line_width',
    'point_size',
    'offset_units',
    'offset_scale',
    'offset_clamp',
    'conservative_raster_dilate',
]
struct_pipe_rasterizer_state._fields_ = [
    ('flatshade', c_uint, 1),
    ('light_twoside', c_uint, 1),
    ('clamp_vertex_color', c_uint, 1),
    ('clamp_fragment_color', c_uint, 1),
    ('front_ccw', c_uint, 1),
    ('cull_face', c_uint, 2),
    ('fill_front', c_uint, 2),
    ('fill_back', c_uint, 2),
    ('offset_point', c_uint, 1),
    ('offset_line', c_uint, 1),
    ('offset_tri', c_uint, 1),
    ('scissor', c_uint, 1),
    ('poly_smooth', c_uint, 1),
    ('poly_stipple_enable', c_uint, 1),
    ('point_smooth', c_uint, 1),
    ('sprite_coord_mode', c_uint, 1),
    ('point_quad_rasterization', c_uint, 1),
    ('point_line_tri_clip', c_uint, 1),
    ('point_size_per_vertex', c_uint, 1),
    ('multisample', c_uint, 1),
    ('no_ms_sample_mask_out', c_uint, 1),
    ('force_persample_interp', c_uint, 1),
    ('line_smooth', c_uint, 1),
    ('line_stipple_enable', c_uint, 1),
    ('line_last_pixel', c_uint, 1),
    ('line_rectangular', c_uint, 1),
    ('conservative_raster_mode', c_uint, 2),
    ('flatshade_first', c_uint, 1),
    ('half_pixel_center', c_uint, 1),
    ('bottom_edge_rule', c_uint, 1),
    ('subpixel_precision_x', c_uint, 4),
    ('subpixel_precision_y', c_uint, 4),
    ('rasterizer_discard', c_uint, 1),
    ('rasterization_stream', c_uint, 2),
    ('tile_raster_order_fixed', c_uint, 1),
    ('tile_raster_order_increasing_x', c_uint, 1),
    ('tile_raster_order_increasing_y', c_uint, 1),
    ('depth_clip_near', c_uint, 1),
    ('depth_clip_far', c_uint, 1),
    ('depth_clamp', c_uint, 1),
    ('clip_halfz', c_uint, 1),
    ('offset_units_unscaled', c_uint, 1),
    ('unclamped_fragment_depth_values', c_uint, 1),
    ('clip_plane_enable', c_uint, 8),
    ('representative_fragment_test', c_uint, 1),
    ('line_stipple_factor', c_uint, 8),
    ('line_stipple_pattern', c_uint, 16),
    ('sprite_coord_enable', uint16_t),
    ('line_width', c_float),
    ('point_size', c_float),
    ('offset_units', c_float),
    ('offset_scale', c_float),
    ('offset_clamp', c_float),
    ('conservative_raster_dilate', c_float),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 234
class struct_pipe_poly_stipple(Structure):
    pass

struct_pipe_poly_stipple.__slots__ = [
    'stipple',
]
struct_pipe_poly_stipple._fields_ = [
    ('stipple', c_uint * int(32)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 240
class struct_pipe_viewport_state(Structure):
    pass

struct_pipe_viewport_state.__slots__ = [
    'scale',
    'translate',
    'swizzle_x',
    'swizzle_y',
    'swizzle_z',
    'swizzle_w',
]
struct_pipe_viewport_state._fields_ = [
    ('scale', c_float * int(3)),
    ('translate', c_float * int(3)),
    ('swizzle_x', enum_pipe_viewport_swizzle),
    ('swizzle_y', enum_pipe_viewport_swizzle),
    ('swizzle_z', enum_pipe_viewport_swizzle),
    ('swizzle_w', enum_pipe_viewport_swizzle),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 251
class struct_pipe_scissor_state(Structure):
    pass

struct_pipe_scissor_state.__slots__ = [
    'minx',
    'miny',
    'maxx',
    'maxy',
]
struct_pipe_scissor_state._fields_ = [
    ('minx', c_uint),
    ('miny', c_uint),
    ('maxx', c_uint),
    ('maxy', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 260
class struct_pipe_clip_state(Structure):
    pass

struct_pipe_clip_state.__slots__ = [
    'ucp',
]
struct_pipe_clip_state._fields_ = [
    ('ucp', (c_float * int(4)) * int(8)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 268
class struct_pipe_stream_output(Structure):
    pass

struct_pipe_stream_output.__slots__ = [
    'register_index',
    'start_component',
    'num_components',
    'output_buffer',
    'dst_offset',
    'stream',
]
struct_pipe_stream_output._fields_ = [
    ('register_index', c_uint, 6),
    ('start_component', c_uint, 2),
    ('num_components', c_uint, 3),
    ('output_buffer', c_uint, 3),
    ('dst_offset', c_uint, 16),
    ('stream', c_uint, 2),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 281
class struct_pipe_stream_output_info(Structure):
    pass

struct_pipe_stream_output_info.__slots__ = [
    'num_outputs',
    'stride',
    'output',
]
struct_pipe_stream_output_info._fields_ = [
    ('num_outputs', c_uint),
    ('stride', uint16_t * int(4)),
    ('output', struct_pipe_stream_output * int(128)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 310
class struct_tgsi_token(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 311
class union_anon_21(Union):
    pass

union_anon_21.__slots__ = [
    'nir',
]
union_anon_21._fields_ = [
    ('nir', POINTER(struct_nir_shader)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 306
class struct_pipe_shader_state(Structure):
    pass

struct_pipe_shader_state.__slots__ = [
    'type',
    'tokens',
    'ir',
    'stream_output',
    'report_compile_error',
    'error_message',
]
struct_pipe_shader_state._fields_ = [
    ('type', enum_pipe_shader_ir),
    ('tokens', POINTER(struct_tgsi_token)),
    ('ir', union_anon_21),
    ('stream_output', struct_pipe_stream_output_info),
    ('report_compile_error', c_bool),
    ('error_message', String),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 334
class struct_pipe_stencil_state(Structure):
    pass

struct_pipe_stencil_state.__slots__ = [
    'enabled',
    'func',
    'fail_op',
    'zpass_op',
    'zfail_op',
    'valuemask',
    'writemask',
]
struct_pipe_stencil_state._fields_ = [
    ('enabled', c_uint, 1),
    ('func', c_uint, 3),
    ('fail_op', c_uint, 3),
    ('zpass_op', c_uint, 3),
    ('zfail_op', c_uint, 3),
    ('valuemask', c_uint, 8),
    ('writemask', c_uint, 8),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 346
class struct_pipe_depth_stencil_alpha_state(Structure):
    pass

struct_pipe_depth_stencil_alpha_state.__slots__ = [
    'stencil',
    'alpha_enabled',
    'alpha_func',
    'depth_enabled',
    'depth_writemask',
    'depth_func',
    'depth_bounds_test',
    'alpha_ref_value',
    'depth_bounds_min',
    'depth_bounds_max',
]
struct_pipe_depth_stencil_alpha_state._fields_ = [
    ('stencil', struct_pipe_stencil_state * int(2)),
    ('alpha_enabled', c_uint, 1),
    ('alpha_func', c_uint, 3),
    ('depth_enabled', c_uint, 1),
    ('depth_writemask', c_uint, 1),
    ('depth_func', c_uint, 3),
    ('depth_bounds_test', c_uint, 1),
    ('alpha_ref_value', c_float),
    ('depth_bounds_min', c_double),
    ('depth_bounds_max', c_double),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 364
class struct_pipe_rt_blend_state(Structure):
    pass

struct_pipe_rt_blend_state.__slots__ = [
    'blend_enable',
    'rgb_func',
    'rgb_src_factor',
    'rgb_dst_factor',
    'alpha_func',
    'alpha_src_factor',
    'alpha_dst_factor',
    'colormask',
]
struct_pipe_rt_blend_state._fields_ = [
    ('blend_enable', c_uint, 1),
    ('rgb_func', c_uint, 3),
    ('rgb_src_factor', c_uint, 5),
    ('rgb_dst_factor', c_uint, 5),
    ('alpha_func', c_uint, 3),
    ('alpha_src_factor', c_uint, 5),
    ('alpha_dst_factor', c_uint, 5),
    ('colormask', c_uint, 4),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 380
class struct_pipe_blend_state(Structure):
    pass

struct_pipe_blend_state.__slots__ = [
    'independent_blend_enable',
    'logicop_enable',
    'logicop_func',
    'dither',
    'alpha_to_coverage',
    'alpha_to_coverage_dither',
    'alpha_to_one',
    'max_rt',
    'advanced_blend_func',
    'blend_coherent',
    'rt',
]
struct_pipe_blend_state._fields_ = [
    ('independent_blend_enable', c_uint, 1),
    ('logicop_enable', c_uint, 1),
    ('logicop_func', c_uint, 4),
    ('dither', c_uint, 1),
    ('alpha_to_coverage', c_uint, 1),
    ('alpha_to_coverage_dither', c_uint, 1),
    ('alpha_to_one', c_uint, 1),
    ('max_rt', c_uint, 3),
    ('advanced_blend_func', c_uint, 4),
    ('blend_coherent', c_uint, 1),
    ('rt', struct_pipe_rt_blend_state * int(8)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 396
class struct_pipe_blend_color(Structure):
    pass

struct_pipe_blend_color.__slots__ = [
    'color',
]
struct_pipe_blend_color._fields_ = [
    ('color', c_float * int(4)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 402
class struct_pipe_stencil_ref(Structure):
    pass

struct_pipe_stencil_ref.__slots__ = [
    'ref_value',
]
struct_pipe_stencil_ref._fields_ = [
    ('ref_value', uint8_t * int(2)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 557
class struct_pipe_resource(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 106
class struct_pipe_context(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 411
class struct_pipe_surface(Structure):
    pass

struct_pipe_surface.__slots__ = [
    'reference',
    'format',
    'nr_samples',
    'first_layer',
    'last_layer',
    'level',
    'texture',
    'context',
]
struct_pipe_surface._fields_ = [
    ('reference', struct_pipe_reference),
    ('format', enum_pipe_format),
    ('nr_samples', c_uint, 16),
    ('first_layer', c_uint, 16),
    ('last_layer', c_uint, 16),
    ('level', c_uint),
    ('texture', POINTER(struct_pipe_resource)),
    ('context', POINTER(struct_pipe_context)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 436
class struct_pipe_framebuffer_state(Structure):
    pass

struct_pipe_framebuffer_state.__slots__ = [
    'width',
    'height',
    'layers',
    'samples',
    'nr_cbufs',
    'pls_enabled',
    'viewmask',
    'cbufs',
    'zsbuf',
    'resolve',
]
struct_pipe_framebuffer_state._fields_ = [
    ('width', uint32_t),
    ('height', uint32_t),
    ('layers', uint16_t),
    ('samples', uint8_t),
    ('nr_cbufs', uint8_t),
    ('pls_enabled', c_bool),
    ('viewmask', uint8_t),
    ('cbufs', struct_pipe_surface * int(8)),
    ('zsbuf', struct_pipe_surface),
    ('resolve', POINTER(struct_pipe_resource)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 459
class struct_pipe_sampler_state(Structure):
    pass

struct_pipe_sampler_state.__slots__ = [
    'wrap_s',
    'wrap_t',
    'wrap_r',
    'min_img_filter',
    'min_mip_filter',
    'mag_img_filter',
    'compare_mode',
    'compare_func',
    'unnormalized_coords',
    'max_anisotropy',
    'seamless_cube_map',
    'border_color_is_integer',
    'reduction_mode',
    'pad',
    'lod_bias',
    'min_lod',
    'max_lod',
    'border_color',
    'border_color_format',
]
struct_pipe_sampler_state._fields_ = [
    ('wrap_s', c_uint, 3),
    ('wrap_t', c_uint, 3),
    ('wrap_r', c_uint, 3),
    ('min_img_filter', c_uint, 1),
    ('min_mip_filter', c_uint, 2),
    ('mag_img_filter', c_uint, 1),
    ('compare_mode', c_uint, 1),
    ('compare_func', c_uint, 3),
    ('unnormalized_coords', c_uint, 1),
    ('max_anisotropy', c_uint, 5),
    ('seamless_cube_map', c_uint, 1),
    ('border_color_is_integer', c_uint, 1),
    ('reduction_mode', c_uint, 2),
    ('pad', c_uint, 5),
    ('lod_bias', c_float),
    ('min_lod', c_float),
    ('max_lod', c_float),
    ('border_color', union_pipe_color_union),
    ('border_color_format', enum_pipe_format),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 481
class struct_pipe_tex2d_from_buf(Structure):
    pass

struct_pipe_tex2d_from_buf.__slots__ = [
    'offset',
    'row_stride',
    'width',
    'height',
]
struct_pipe_tex2d_from_buf._fields_ = [
    ('offset', c_uint),
    ('row_stride', uint16_t),
    ('width', uint16_t),
    ('height', uint16_t),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 508
class struct_anon_22(Structure):
    pass

struct_anon_22.__slots__ = [
    'first_layer',
    'last_layer',
    'first_level',
    'last_level',
]
struct_anon_22._fields_ = [
    ('first_layer', c_uint, 16),
    ('last_layer', c_uint, 16),
    ('first_level', c_uint, 8),
    ('last_level', c_uint, 8),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 514
class struct_anon_23(Structure):
    pass

struct_anon_23.__slots__ = [
    'offset',
    'size',
]
struct_anon_23._fields_ = [
    ('offset', c_uint),
    ('size', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 507
class union_anon_24(Union):
    pass

union_anon_24.__slots__ = [
    'tex',
    'buf',
    'tex2d_from_buf',
]
union_anon_24._fields_ = [
    ('tex', struct_anon_22),
    ('buf', struct_anon_23),
    ('tex2d_from_buf', struct_pipe_tex2d_from_buf),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 492
class struct_pipe_sampler_view(Structure):
    pass

struct_pipe_sampler_view.__slots__ = [
    'reference',
    'format',
    'astc_decode_format',
    'is_tex2d_from_buf',
    'target',
    'swizzle_r',
    'swizzle_g',
    'swizzle_b',
    'swizzle_a',
    'texture',
    'context',
    'u',
]
struct_pipe_sampler_view._fields_ = [
    ('reference', struct_pipe_reference),
    ('format', enum_pipe_format),
    ('astc_decode_format', c_uint, 2),
    ('is_tex2d_from_buf', c_bool, 1),
    ('target', enum_pipe_texture_target),
    ('swizzle_r', c_uint, 3),
    ('swizzle_g', c_uint, 3),
    ('swizzle_b', c_uint, 3),
    ('swizzle_a', c_uint, 3),
    ('texture', POINTER(struct_pipe_resource)),
    ('context', POINTER(struct_pipe_context)),
    ('u', union_anon_24),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 538
class struct_anon_25(Structure):
    pass

struct_anon_25.__slots__ = [
    'first_layer',
    'last_layer',
    'level',
    'single_layer_view',
    'is_2d_view_of_3d',
]
struct_anon_25._fields_ = [
    ('first_layer', c_uint, 16),
    ('last_layer', c_uint, 16),
    ('level', c_uint, 8),
    ('single_layer_view', c_bool),
    ('is_2d_view_of_3d', c_bool),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 545
class struct_anon_26(Structure):
    pass

struct_anon_26.__slots__ = [
    'offset',
    'size',
]
struct_anon_26._fields_ = [
    ('offset', c_uint),
    ('size', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 537
class union_anon_27(Union):
    pass

union_anon_27.__slots__ = [
    'tex',
    'buf',
    'tex2d_from_buf',
]
union_anon_27._fields_ = [
    ('tex', struct_anon_25),
    ('buf', struct_anon_26),
    ('tex2d_from_buf', struct_pipe_tex2d_from_buf),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 531
class struct_pipe_image_view(Structure):
    pass

struct_pipe_image_view.__slots__ = [
    'resource',
    'format',
    'access',
    'shader_access',
    'u',
]
struct_pipe_image_view._fields_ = [
    ('resource', POINTER(struct_pipe_resource)),
    ('format', enum_pipe_format),
    ('access', uint16_t),
    ('shader_access', uint16_t),
    ('u', union_anon_27),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 560
class union_anon_28(Union):
    pass

union_anon_28.__slots__ = [
    '__cl_space',
    'reference',
]
union_anon_28._fields_ = [
    ('__cl_space', c_char * int(64)),
    ('reference', struct_pipe_reference),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 600
class struct_pipe_screen(Structure):
    pass

struct_pipe_resource.__slots__ = [
    'unnamed_1',
    'width0',
    'height0',
    'depth0',
    'array_size',
    'format',
    'target',
    'last_level',
    'nr_samples',
    'nr_storage_samples',
    'nr_sparse_levels',
    'compression_rate',
    'usage',
    'bind',
    'flags',
    'next',
    'screen',
]
struct_pipe_resource._anonymous_ = [
    'unnamed_1',
]
struct_pipe_resource._fields_ = [
    ('unnamed_1', union_anon_28),
    ('width0', uint32_t),
    ('height0', uint32_t),
    ('depth0', uint16_t),
    ('array_size', uint16_t),
    ('format', enum_pipe_format),
    ('target', enum_pipe_texture_target),
    ('last_level', uint8_t),
    ('nr_samples', uint8_t),
    ('nr_storage_samples', uint8_t),
    ('nr_sparse_levels', uint8_t),
    ('compression_rate', c_uint, 4),
    ('usage', enum_pipe_resource_usage),
    ('bind', uint32_t),
    ('flags', uint32_t),
    ('next', POINTER(struct_pipe_resource)),
    ('screen', POINTER(struct_pipe_screen)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 606
class struct_pipe_memory_allocation(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 611
class struct_pipe_transfer(Structure):
    pass

struct_pipe_transfer.__slots__ = [
    'resource',
    'usage',
    'level',
    'box',
    'stride',
    'layer_stride',
    'offset',
]
struct_pipe_transfer._fields_ = [
    ('resource', POINTER(struct_pipe_resource)),
    ('usage', enum_pipe_map_flags),
    ('level', c_uint, 8),
    ('box', struct_pipe_box),
    ('stride', c_uint),
    ('layer_stride', uintptr_t),
    ('offset', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 637
class union_anon_29(Union):
    pass

union_anon_29.__slots__ = [
    'resource',
    'user',
]
union_anon_29._fields_ = [
    ('resource', POINTER(struct_pipe_resource)),
    ('user', POINTER(None)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 632
class struct_pipe_vertex_buffer(Structure):
    pass

struct_pipe_vertex_buffer.__slots__ = [
    'is_user_buffer',
    'buffer_offset',
    'buffer',
]
struct_pipe_vertex_buffer._fields_ = [
    ('is_user_buffer', c_bool),
    ('buffer_offset', c_uint),
    ('buffer', union_anon_29),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 648
class struct_pipe_constant_buffer(Structure):
    pass

struct_pipe_constant_buffer.__slots__ = [
    'buffer',
    'buffer_offset',
    'buffer_size',
    'user_buffer',
]
struct_pipe_constant_buffer._fields_ = [
    ('buffer', POINTER(struct_pipe_resource)),
    ('buffer_offset', c_uint),
    ('buffer_size', c_uint),
    ('user_buffer', POINTER(None)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 660
class struct_pipe_shader_buffer(Structure):
    pass

struct_pipe_shader_buffer.__slots__ = [
    'buffer',
    'buffer_offset',
    'buffer_size',
]
struct_pipe_shader_buffer._fields_ = [
    ('buffer', POINTER(struct_pipe_resource)),
    ('buffer_offset', c_uint),
    ('buffer_size', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 687
class struct_pipe_stream_output_target(Structure):
    pass

struct_pipe_stream_output_target.__slots__ = [
    'reference',
    'buffer',
    'context',
    'buffer_offset',
    'buffer_size',
]
struct_pipe_stream_output_target._fields_ = [
    ('reference', struct_pipe_reference),
    ('buffer', POINTER(struct_pipe_resource)),
    ('context', POINTER(struct_pipe_context)),
    ('buffer_offset', c_uint),
    ('buffer_size', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 701
class struct_pipe_vertex_element(Structure):
    pass

struct_pipe_vertex_element.__slots__ = [
    'src_offset',
    'vertex_buffer_index',
    'dual_slot',
    'src_format',
    'src_stride',
    'instance_divisor',
]
struct_pipe_vertex_element._fields_ = [
    ('src_offset', uint16_t),
    ('vertex_buffer_index', uint8_t, 7),
    ('dual_slot', c_bool, 1),
    ('src_format', uint8_t),
    ('src_stride', uint32_t),
    ('instance_divisor', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 759
class struct_anon_30(Structure):
    pass

struct_anon_30.__slots__ = [
    'indexbuf',
    'vbuffer',
    'num_elements',
    'elements',
    'full_velem_mask',
]
struct_anon_30._fields_ = [
    ('indexbuf', POINTER(struct_pipe_resource)),
    ('vbuffer', struct_pipe_vertex_buffer),
    ('num_elements', c_uint),
    ('elements', struct_pipe_vertex_element * int(32)),
    ('full_velem_mask', uint32_t),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 751
class struct_pipe_vertex_state(Structure):
    pass

struct_pipe_vertex_state.__slots__ = [
    'reference',
    'screen',
    'input',
]
struct_pipe_vertex_state._fields_ = [
    ('reference', struct_pipe_reference),
    ('screen', POINTER(struct_pipe_screen)),
    ('input', struct_anon_30),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 768
class struct_pipe_draw_indirect_info(Structure):
    pass

struct_pipe_draw_indirect_info.__slots__ = [
    'offset',
    'stride',
    'draw_count',
    'indirect_draw_count_offset',
    'buffer',
    'indirect_draw_count',
    'count_from_stream_output',
]
struct_pipe_draw_indirect_info._fields_ = [
    ('offset', c_uint),
    ('stride', c_uint),
    ('draw_count', c_uint),
    ('indirect_draw_count_offset', c_uint),
    ('buffer', POINTER(struct_pipe_resource)),
    ('indirect_draw_count', POINTER(struct_pipe_resource)),
    ('count_from_stream_output', POINTER(struct_pipe_stream_output_target)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 819
class struct_pipe_draw_start_count_bias(Structure):
    pass

struct_pipe_draw_start_count_bias.__slots__ = [
    'start',
    'count',
    'index_bias',
]
struct_pipe_draw_start_count_bias._fields_ = [
    ('start', c_uint),
    ('count', c_uint),
    ('index_bias', c_int),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 833
class struct_pipe_draw_vertex_state_info(Structure):
    pass

struct_pipe_draw_vertex_state_info.__slots__ = [
    'mode',
    'take_vertex_state_ownership',
]
struct_pipe_draw_vertex_state_info._fields_ = [
    ('mode', enum_mesa_prim),
    ('take_vertex_state_ownership', c_bool),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 884
class union_anon_31(Union):
    pass

union_anon_31.__slots__ = [
    'resource',
    'user',
]
union_anon_31._fields_ = [
    ('resource', POINTER(struct_pipe_resource)),
    ('user', POINTER(None)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 847
class struct_pipe_draw_info(Structure):
    pass

struct_pipe_draw_info.__slots__ = [
    'mode',
    'index_size',
    'primitive_restart',
    'has_user_indices',
    'index_bounds_valid',
    'increment_draw_id',
    'index_bias_varies',
    'was_line_loop',
    '_pad',
    'start_instance',
    'instance_count',
    'restart_index',
    'index',
    'min_index',
    'max_index',
]
struct_pipe_draw_info._fields_ = [
    ('mode', enum_mesa_prim),
    ('index_size', uint16_t),
    ('primitive_restart', c_bool, 1),
    ('has_user_indices', c_bool, 1),
    ('index_bounds_valid', c_bool, 1),
    ('increment_draw_id', c_bool, 1),
    ('index_bias_varies', c_bool, 1),
    ('was_line_loop', c_bool, 1),
    ('_pad', uint8_t, 2),
    ('start_instance', c_uint),
    ('instance_count', c_uint),
    ('restart_index', c_uint),
    ('index', union_anon_31),
    ('min_index', c_uint),
    ('max_index', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 900
class struct_anon_32(Structure):
    pass

struct_anon_32.__slots__ = [
    'resource',
    'level',
    'box',
    'format',
]
struct_anon_32._fields_ = [
    ('resource', POINTER(struct_pipe_resource)),
    ('level', c_uint),
    ('box', struct_pipe_box),
    ('format', enum_pipe_format),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 898
class struct_pipe_blit_info(Structure):
    pass

struct_pipe_blit_info.__slots__ = [
    'dst',
    'src',
    'mask',
    'filter',
    'dst_sample',
    'sample0_only',
    'scissor_enable',
    'scissor',
    'swizzle_enable',
    'swizzle',
    'window_rectangle_include',
    'num_window_rectangles',
    'window_rectangles',
    'render_condition_enable',
    'alpha_blend',
]
struct_pipe_blit_info._fields_ = [
    ('dst', struct_anon_32),
    ('src', struct_anon_32),
    ('mask', c_uint),
    ('filter', c_uint),
    ('dst_sample', uint8_t),
    ('sample0_only', c_bool),
    ('scissor_enable', c_bool),
    ('scissor', struct_pipe_scissor_state),
    ('swizzle_enable', c_bool),
    ('swizzle', uint8_t * int(4)),
    ('window_rectangle_include', c_bool),
    ('num_window_rectangles', c_uint),
    ('window_rectangles', struct_pipe_scissor_state * int(8)),
    ('render_condition_enable', c_bool),
    ('alpha_blend', c_bool),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 937
class struct_pipe_grid_info(Structure):
    pass

struct_pipe_grid_info.__slots__ = [
    'variable_shared_mem',
    'work_dim',
    'block',
    'last_block',
    'grid',
    'grid_base',
    'indirect',
    'indirect_offset',
    'indirect_stride',
    'draw_count',
    'indirect_draw_count_offset',
    'indirect_draw_count',
    'num_globals',
    'globals',
]
struct_pipe_grid_info._fields_ = [
    ('variable_shared_mem', uint32_t),
    ('work_dim', uint),
    ('block', uint * int(3)),
    ('last_block', uint * int(3)),
    ('grid', uint * int(3)),
    ('grid_base', uint * int(3)),
    ('indirect', POINTER(struct_pipe_resource)),
    ('indirect_offset', c_uint),
    ('indirect_stride', c_uint),
    ('draw_count', c_uint),
    ('indirect_draw_count_offset', c_uint),
    ('indirect_draw_count', POINTER(struct_pipe_resource)),
    ('num_globals', uint32_t),
    ('globals', POINTER(POINTER(struct_pipe_resource))),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1014
class struct_pipe_tensor(Structure):
    pass

struct_pipe_tensor.__slots__ = [
    'data',
    'index',
    'dims',
    'scale',
    'scales',
    'zero_point',
    'zero_points',
    'is_signed',
    'type_size',
]
struct_pipe_tensor._fields_ = [
    ('data', POINTER(uint8_t)),
    ('index', c_uint),
    ('dims', c_uint * int(4)),
    ('scale', c_float),
    ('scales', POINTER(c_float)),
    ('zero_point', c_int),
    ('zero_points', POINTER(c_int)),
    ('is_signed', c_bool),
    ('type_size', uint8_t),
]

enum_pipe_ml_operation_type = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_ADD = 0# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_CONVOLUTION = (PIPE_ML_OPERATION_TYPE_ADD + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_POOLING = (PIPE_ML_OPERATION_TYPE_CONVOLUTION + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_CONCATENATION = (PIPE_ML_OPERATION_TYPE_POOLING + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_SPLIT = (PIPE_ML_OPERATION_TYPE_CONCATENATION + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_PAD = (PIPE_ML_OPERATION_TYPE_SPLIT + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_FULLY_CONNECTED = (PIPE_ML_OPERATION_TYPE_PAD + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_RESHAPE = (PIPE_ML_OPERATION_TYPE_FULLY_CONNECTED + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_RELU = (PIPE_ML_OPERATION_TYPE_RESHAPE + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_ABSOLUTE = (PIPE_ML_OPERATION_TYPE_RELU + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_LOGISTIC = (PIPE_ML_OPERATION_TYPE_ABSOLUTE + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_SUBTRACT = (PIPE_ML_OPERATION_TYPE_LOGISTIC + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_TRANSPOSE = (PIPE_ML_OPERATION_TYPE_SUBTRACT + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_STRIDED_SLICE = (PIPE_ML_OPERATION_TYPE_TRANSPOSE + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

PIPE_ML_OPERATION_TYPE_RESIZE = (PIPE_ML_OPERATION_TYPE_STRIDED_SLICE + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1053

enum_pipe_ml_pooling_type = c_int# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1071

PIPE_ML_POOLING_TYPE_AVG = 0# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1071

PIPE_ML_POOLING_TYPE_MAX = (PIPE_ML_POOLING_TYPE_AVG + 1)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1071

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1099
class struct_anon_33(Structure):
    pass

struct_anon_33.__slots__ = [
    'weight_tensor',
    'bias_tensor',
    'stride_x',
    'stride_y',
    'padding_top',
    'padding_bottom',
    'padding_left',
    'padding_right',
    'pointwise',
    'depthwise',
    'relu',
    'dilation_width_factor',
    'dilation_height_factor',
]
struct_anon_33._fields_ = [
    ('weight_tensor', POINTER(struct_pipe_tensor)),
    ('bias_tensor', POINTER(struct_pipe_tensor)),
    ('stride_x', c_uint),
    ('stride_y', c_uint),
    ('padding_top', c_uint),
    ('padding_bottom', c_uint),
    ('padding_left', c_uint),
    ('padding_right', c_uint),
    ('pointwise', c_bool),
    ('depthwise', c_bool),
    ('relu', c_bool),
    ('dilation_width_factor', c_uint),
    ('dilation_height_factor', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1148
class struct_anon_34(Structure):
    pass

struct_anon_34.__slots__ = [
    'type',
    'stride_x',
    'stride_y',
    'filter_width',
    'filter_height',
    'padding_top',
    'padding_bottom',
    'padding_left',
    'padding_right',
]
struct_anon_34._fields_ = [
    ('type', enum_pipe_ml_pooling_type),
    ('stride_x', c_uint),
    ('stride_y', c_uint),
    ('filter_width', c_uint),
    ('filter_height', c_uint),
    ('padding_top', c_uint),
    ('padding_bottom', c_uint),
    ('padding_left', c_uint),
    ('padding_right', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1184
class struct_anon_35(Structure):
    pass

struct_anon_35.__slots__ = [
    'before_x',
    'after_x',
    'before_y',
    'after_y',
    'before_z',
    'after_z',
]
struct_anon_35._fields_ = [
    ('before_x', c_uint),
    ('after_x', c_uint),
    ('before_y', c_uint),
    ('after_y', c_uint),
    ('before_z', c_uint),
    ('after_z', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1216
class struct_anon_36(Structure):
    pass

struct_anon_36.__slots__ = [
    'weight_tensor',
    'bias_tensor',
    'relu',
]
struct_anon_36._fields_ = [
    ('weight_tensor', POINTER(struct_pipe_tensor)),
    ('bias_tensor', POINTER(struct_pipe_tensor)),
    ('relu', c_bool),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1232
class struct_anon_37(Structure):
    pass

struct_anon_37.__slots__ = [
    'relu',
]
struct_anon_37._fields_ = [
    ('relu', c_bool),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1239
class struct_anon_38(Structure):
    pass

struct_anon_38.__slots__ = [
    'axis',
]
struct_anon_38._fields_ = [
    ('axis', c_int),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1246
class struct_anon_39(Structure):
    pass

struct_anon_39.__slots__ = [
    'axis',
]
struct_anon_39._fields_ = [
    ('axis', c_int),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1253
class struct_anon_40(Structure):
    pass

struct_anon_40.__slots__ = [
    'shape',
]
struct_anon_40._fields_ = [
    ('shape', c_uint * int(4)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1260
class struct_anon_41(Structure):
    pass

struct_anon_41.__slots__ = [
    'perm',
]
struct_anon_41._fields_ = [
    ('perm', c_uint * int(4)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1264
class struct_anon_42(Structure):
    pass

struct_anon_42.__slots__ = [
    'begin',
    'end',
    'strides',
]
struct_anon_42._fields_ = [
    ('begin', c_int * int(4)),
    ('end', c_int * int(4)),
    ('strides', c_int * int(4)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1098
class union_anon_43(Union):
    pass

union_anon_43.__slots__ = [
    'conv',
    'pooling',
    'pad',
    'fcon',
    'add',
    'conc',
    'split',
    'reshape',
    'transpose',
    'slice',
]
union_anon_43._fields_ = [
    ('conv', struct_anon_33),
    ('pooling', struct_anon_34),
    ('pad', struct_anon_35),
    ('fcon', struct_anon_36),
    ('add', struct_anon_37),
    ('conc', struct_anon_38),
    ('split', struct_anon_39),
    ('reshape', struct_anon_40),
    ('transpose', struct_anon_41),
    ('slice', struct_anon_42),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1079
class struct_pipe_ml_operation(Structure):
    pass

struct_pipe_ml_operation.__slots__ = [
    'type',
    'input_tensors',
    'input_count',
    'output_tensors',
    'output_count',
    'unnamed_1',
]
struct_pipe_ml_operation._anonymous_ = [
    'unnamed_1',
]
struct_pipe_ml_operation._fields_ = [
    ('type', enum_pipe_ml_operation_type),
    ('input_tensors', POINTER(POINTER(struct_pipe_tensor))),
    ('input_count', c_uint),
    ('output_tensors', POINTER(POINTER(struct_pipe_tensor))),
    ('output_count', c_uint),
    ('unnamed_1', union_anon_43),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1288
class struct_pipe_ml_device(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1276
class struct_pipe_ml_subgraph(Structure):
    pass

struct_pipe_ml_subgraph.__slots__ = [
    'device',
]
struct_pipe_ml_subgraph._fields_ = [
    ('device', POINTER(struct_pipe_ml_device)),
]

struct_pipe_ml_device.__slots__ = [
    'id',
    'ml_operation_supported',
    'ml_subgraph_create',
    'ml_subgraph_serialize',
    'ml_subgraph_destroy',
]
struct_pipe_ml_device._fields_ = [
    ('id', String),
    ('ml_operation_supported', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_ml_device), POINTER(struct_pipe_ml_operation))),
    ('ml_subgraph_create', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_ml_subgraph)), POINTER(struct_pipe_ml_device), POINTER(struct_pipe_ml_operation), c_uint)),
    ('ml_subgraph_serialize', CFUNCTYPE(UNCHECKED(POINTER(uint8_t)), POINTER(struct_pipe_ml_device), POINTER(struct_pipe_ml_subgraph), POINTER(c_size_t))),
    ('ml_subgraph_destroy', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_ml_device), POINTER(struct_pipe_ml_subgraph))),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1337
class struct_pipe_compute_state(Structure):
    pass

struct_pipe_compute_state.__slots__ = [
    'ir_type',
    'prog',
    'static_shared_mem',
]
struct_pipe_compute_state._fields_ = [
    ('ir_type', enum_pipe_shader_ir),
    ('prog', POINTER(None)),
    ('static_shared_mem', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1344
class struct_pipe_compute_state_object_info(Structure):
    pass

struct_pipe_compute_state_object_info.__slots__ = [
    'max_threads',
    'preferred_simd_size',
    'simd_sizes',
    'private_memory',
]
struct_pipe_compute_state_object_info._fields_ = [
    ('max_threads', c_uint),
    ('preferred_simd_size', c_uint),
    ('simd_sizes', c_uint),
    ('private_memory', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1376
class struct_pipe_device_reset_callback(Structure):
    pass

struct_pipe_device_reset_callback.__slots__ = [
    'reset',
    'data',
]
struct_pipe_device_reset_callback._fields_ = [
    ('reset', CFUNCTYPE(UNCHECKED(None), POINTER(None), enum_pipe_reset_status)),
    ('data', POINTER(None)),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1392
class struct_pipe_memory_info(Structure):
    pass

struct_pipe_memory_info.__slots__ = [
    'total_device_memory',
    'avail_device_memory',
    'total_staging_memory',
    'avail_staging_memory',
    'device_memory_evicted',
    'nr_device_memory_evictions',
]
struct_pipe_memory_info._fields_ = [
    ('total_device_memory', c_uint),
    ('avail_device_memory', c_uint),
    ('total_staging_memory', c_uint),
    ('avail_staging_memory', c_uint),
    ('device_memory_evicted', c_uint),
    ('nr_device_memory_evictions', c_uint),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1405
class struct_pipe_memory_object(Structure):
    pass

struct_pipe_memory_object.__slots__ = [
    'dedicated',
]
struct_pipe_memory_object._fields_ = [
    ('dedicated', c_bool),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1413
class struct_pipe_vm_allocation(Structure):
    pass

struct_pipe_vm_allocation.__slots__ = [
    'start',
    'size',
]
struct_pipe_vm_allocation._fields_ = [
    ('start', uint64_t),
    ('size', uint64_t),
]

# src/gallium/include/frontend/winsys_handle.h: 90
class union_anon_44(Union):
    pass

union_anon_44.__slots__ = [
    'com_obj',
    'name',
]
union_anon_44._fields_ = [
    ('com_obj', POINTER(None)),
    ('name', POINTER(None)),
]

# src/gallium/include/frontend/winsys_handle.h: 26
class struct_winsys_handle(Structure):
    pass

struct_winsys_handle.__slots__ = [
    'type',
    'layer',
    'plane',
    'handle',
    'stride',
    'array_stride',
    'image_stride',
    'offset',
    'format',
    'modifier',
    'unnamed_1',
    'size',
]
struct_winsys_handle._anonymous_ = [
    'unnamed_1',
]
struct_winsys_handle._fields_ = [
    ('type', c_uint),
    ('layer', c_uint),
    ('plane', c_uint),
    ('handle', c_uint),
    ('stride', c_uint),
    ('array_stride', c_uint),
    ('image_stride', c_uint),
    ('offset', c_uint),
    ('format', uint64_t),
    ('modifier', uint64_t),
    ('unnamed_1', union_anon_44),
    ('size', uint64_t),
]

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 58
class struct_pipe_fence_handle(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 61
class struct_pipe_query(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 64
class struct_pipe_resolve_info(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 78
class struct_pipe_video_buffer(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 79
class struct_pipe_video_codec(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 86
class struct_u_log_context(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 87
class struct_u_upload_mgr(Structure):
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 89
class struct_u_vbuf(Structure):
    pass

pipe_draw_func = CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_draw_info), c_uint, POINTER(struct_pipe_draw_indirect_info), POINTER(struct_pipe_draw_start_count_bias), c_uint)# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 93

struct_pipe_context.__slots__ = [
    'screen',
    'priv',
    'draw',
    'vbuf',
    'stream_uploader',
    'const_uploader',
    'debug',
    'destroy',
    'draw_vbo',
    'draw_vertex_state',
    'render_condition',
    'render_condition_mem',
    'create_query',
    'create_batch_query',
    'destroy_query',
    'begin_query',
    'end_query',
    'get_query_result',
    'get_query_result_resource',
    'set_active_query_state',
    'init_intel_perf_query_info',
    'get_intel_perf_query_info',
    'get_intel_perf_query_counter_info',
    'new_intel_perf_query_obj',
    'begin_intel_perf_query',
    'end_intel_perf_query',
    'delete_intel_perf_query',
    'wait_intel_perf_query',
    'is_intel_perf_query_ready',
    'get_intel_perf_query_data',
    'link_shader',
    'create_blend_state',
    'bind_blend_state',
    'delete_blend_state',
    'create_sampler_state',
    'bind_sampler_states',
    'delete_sampler_state',
    'create_rasterizer_state',
    'bind_rasterizer_state',
    'delete_rasterizer_state',
    'create_depth_stencil_alpha_state',
    'bind_depth_stencil_alpha_state',
    'delete_depth_stencil_alpha_state',
    'create_fs_state',
    'bind_fs_state',
    'delete_fs_state',
    'create_vs_state',
    'bind_vs_state',
    'delete_vs_state',
    'create_gs_state',
    'bind_gs_state',
    'delete_gs_state',
    'create_tcs_state',
    'bind_tcs_state',
    'delete_tcs_state',
    'create_tes_state',
    'bind_tes_state',
    'delete_tes_state',
    'create_vertex_elements_state',
    'bind_vertex_elements_state',
    'delete_vertex_elements_state',
    'create_ts_state',
    'bind_ts_state',
    'delete_ts_state',
    'create_ms_state',
    'bind_ms_state',
    'delete_ms_state',
    'set_blend_color',
    'set_stencil_ref',
    'set_sample_mask',
    'set_min_samples',
    'set_clip_state',
    'set_constant_buffer',
    'set_inlinable_constants',
    'set_framebuffer_state',
    'set_sample_locations',
    'set_polygon_stipple',
    'set_scissor_states',
    'set_window_rectangles',
    'set_viewport_states',
    'set_sampler_views',
    'set_tess_state',
    'set_patch_vertices',
    'set_debug_callback',
    'set_shader_buffers',
    'set_hw_atomic_buffers',
    'set_shader_images',
    'set_vertex_buffers',
    'create_stream_output_target',
    'stream_output_target_destroy',
    'set_stream_output_targets',
    'stream_output_target_offset',
    'set_frontend_noop',
    'resource_copy_region',
    'image_copy_buffer',
    'blit',
    'clear',
    'clear_render_target',
    'clear_depth_stencil',
    'clear_texture',
    'clear_buffer',
    'evaluate_depth_buffer',
    'flush',
    'create_fence_fd',
    'fence_server_sync',
    'fence_server_signal',
    'create_sampler_view',
    'sampler_view_destroy',
    'sampler_view_release',
    'create_surface',
    'surface_destroy',
    'buffer_map',
    'transfer_flush_region',
    'buffer_unmap',
    'texture_map',
    'texture_unmap',
    'buffer_subdata',
    'texture_subdata',
    'texture_barrier',
    'memory_barrier',
    'resource_commit',
    'resource_release',
    'create_video_codec',
    'create_video_buffer',
    'create_compute_state',
    'bind_compute_state',
    'delete_compute_state',
    'get_compute_state_info',
    'get_compute_state_subgroup_size',
    'set_global_binding',
    'launch_grid',
    'draw_mesh_tasks',
    'svm_migrate',
    'get_sample_position',
    'get_timestamp',
    'flush_resource',
    'invalidate_resource',
    'get_device_reset_status',
    'set_device_reset_callback',
    'dump_debug_state',
    'set_log_context',
    'emit_string_marker',
    'generate_mipmap',
    'create_texture_handle',
    'delete_texture_handle',
    'make_texture_handle_resident',
    'create_image_handle',
    'delete_image_handle',
    'make_image_handle_resident',
    'callback',
    'set_context_param',
    'create_video_buffer_with_modifiers',
    'video_buffer_from_handle',
    'ml_subgraph_invoke',
    'ml_subgraph_read_output',
    'ml_subgraph_deserialize',
]
struct_pipe_context._fields_ = [
    ('screen', POINTER(struct_pipe_screen)),
    ('priv', POINTER(None)),
    ('draw', POINTER(None)),
    ('vbuf', POINTER(struct_u_vbuf)),
    ('stream_uploader', POINTER(struct_u_upload_mgr)),
    ('const_uploader', POINTER(struct_u_upload_mgr)),
    ('debug', struct_util_debug_callback),
    ('destroy', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context))),
    ('draw_vbo', pipe_draw_func),
    ('draw_vertex_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_vertex_state), uint32_t, struct_pipe_draw_vertex_state_info, POINTER(struct_pipe_draw_start_count_bias), c_uint)),
    ('render_condition', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_query), c_bool, enum_pipe_render_cond_flag)),
    ('render_condition_mem', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), uint32_t, c_bool)),
    ('create_query', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_query)), POINTER(struct_pipe_context), c_uint, c_uint)),
    ('create_batch_query', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_query)), POINTER(struct_pipe_context), c_uint, POINTER(c_uint))),
    ('destroy_query', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_query))),
    ('begin_query', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_context), POINTER(struct_pipe_query))),
    ('end_query', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_context), POINTER(struct_pipe_query))),
    ('get_query_result', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_context), POINTER(struct_pipe_query), c_bool, POINTER(union_pipe_query_result))),
    ('get_query_result_resource', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_query), enum_pipe_query_flags, enum_pipe_query_value_type, c_int, POINTER(struct_pipe_resource), c_uint)),
    ('set_active_query_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_bool)),
    ('init_intel_perf_query_info', CFUNCTYPE(UNCHECKED(c_uint), POINTER(struct_pipe_context))),
    ('get_intel_perf_query_info', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, POINTER(POINTER(c_char)), POINTER(uint32_t), POINTER(uint32_t), POINTER(uint32_t))),
    ('get_intel_perf_query_counter_info', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, c_uint, POINTER(POINTER(c_char)), POINTER(POINTER(c_char)), POINTER(uint32_t), POINTER(uint32_t), POINTER(uint32_t), POINTER(uint32_t), POINTER(uint64_t))),
    ('new_intel_perf_query_obj', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_query)), POINTER(struct_pipe_context), c_uint)),
    ('begin_intel_perf_query', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_context), POINTER(struct_pipe_query))),
    ('end_intel_perf_query', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_query))),
    ('delete_intel_perf_query', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_query))),
    ('wait_intel_perf_query', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_query))),
    ('is_intel_perf_query_ready', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_context), POINTER(struct_pipe_query))),
    ('get_intel_perf_query_data', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_context), POINTER(struct_pipe_query), c_size_t, POINTER(uint32_t), POINTER(uint32_t))),
    ('link_shader', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(POINTER(None)))),
    ('create_blend_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_blend_state))),
    ('bind_blend_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_blend_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_sampler_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_sampler_state))),
    ('bind_sampler_states', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), mesa_shader_stage, c_uint, c_uint, POINTER(POINTER(None)))),
    ('delete_sampler_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_rasterizer_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_rasterizer_state))),
    ('bind_rasterizer_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_rasterizer_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_depth_stencil_alpha_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_depth_stencil_alpha_state))),
    ('bind_depth_stencil_alpha_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_depth_stencil_alpha_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_fs_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_shader_state))),
    ('bind_fs_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_fs_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_vs_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_shader_state))),
    ('bind_vs_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_vs_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_gs_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_shader_state))),
    ('bind_gs_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_gs_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_tcs_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_shader_state))),
    ('bind_tcs_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_tcs_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_tes_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_shader_state))),
    ('bind_tes_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_tes_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_vertex_elements_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), c_uint, POINTER(struct_pipe_vertex_element))),
    ('bind_vertex_elements_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_vertex_elements_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_ts_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_shader_state))),
    ('bind_ts_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_ts_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('create_ms_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_shader_state))),
    ('bind_ms_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_ms_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('set_blend_color', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_blend_color))),
    ('set_stencil_ref', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), struct_pipe_stencil_ref)),
    ('set_sample_mask', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint)),
    ('set_min_samples', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint)),
    ('set_clip_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_clip_state))),
    ('set_constant_buffer', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), mesa_shader_stage, uint, POINTER(struct_pipe_constant_buffer))),
    ('set_inlinable_constants', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), mesa_shader_stage, uint, POINTER(uint32_t))),
    ('set_framebuffer_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_framebuffer_state))),
    ('set_sample_locations', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_size_t, POINTER(uint8_t))),
    ('set_polygon_stipple', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_poly_stipple))),
    ('set_scissor_states', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, c_uint, POINTER(struct_pipe_scissor_state))),
    ('set_window_rectangles', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_bool, c_uint, POINTER(struct_pipe_scissor_state))),
    ('set_viewport_states', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, c_uint, POINTER(struct_pipe_viewport_state))),
    ('set_sampler_views', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), mesa_shader_stage, c_uint, c_uint, c_uint, POINTER(POINTER(struct_pipe_sampler_view)))),
    ('set_tess_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_float * int(4), c_float * int(2))),
    ('set_patch_vertices', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), uint8_t)),
    ('set_debug_callback', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_util_debug_callback))),
    ('set_shader_buffers', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), mesa_shader_stage, c_uint, c_uint, POINTER(struct_pipe_shader_buffer), c_uint)),
    ('set_hw_atomic_buffers', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, c_uint, POINTER(struct_pipe_shader_buffer))),
    ('set_shader_images', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), mesa_shader_stage, c_uint, c_uint, c_uint, POINTER(struct_pipe_image_view))),
    ('set_vertex_buffers', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, POINTER(struct_pipe_vertex_buffer))),
    ('create_stream_output_target', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_stream_output_target)), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, c_uint)),
    ('stream_output_target_destroy', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_stream_output_target))),
    ('set_stream_output_targets', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, POINTER(POINTER(struct_pipe_stream_output_target)), POINTER(c_uint), enum_mesa_prim)),
    ('stream_output_target_offset', CFUNCTYPE(UNCHECKED(uint32_t), POINTER(struct_pipe_stream_output_target))),
    ('set_frontend_noop', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_bool)),
    ('resource_copy_region', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, c_uint, c_uint, c_uint, POINTER(struct_pipe_resource), c_uint, POINTER(struct_pipe_box))),
    ('image_copy_buffer', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), POINTER(struct_pipe_resource), c_uint, c_uint, c_uint, c_uint, POINTER(struct_pipe_box))),
    ('blit', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_blit_info))),
    ('clear', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, uint32_t, uint8_t, POINTER(struct_pipe_scissor_state), POINTER(union_pipe_color_union), c_double, c_uint)),
    ('clear_render_target', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_surface), POINTER(union_pipe_color_union), c_uint, c_uint, c_uint, c_uint, c_bool)),
    ('clear_depth_stencil', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_surface), c_uint, c_double, c_uint, c_uint, c_uint, c_uint, c_uint, c_bool)),
    ('clear_texture', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, POINTER(struct_pipe_box), POINTER(None))),
    ('clear_buffer', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, c_uint, POINTER(None), c_int)),
    ('evaluate_depth_buffer', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context))),
    ('flush', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(POINTER(struct_pipe_fence_handle)), c_uint)),
    ('create_fence_fd', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(POINTER(struct_pipe_fence_handle)), c_int, enum_pipe_fd_type)),
    ('fence_server_sync', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_fence_handle), uint64_t)),
    ('fence_server_signal', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_fence_handle), uint64_t)),
    ('create_sampler_view', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_sampler_view)), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), POINTER(struct_pipe_sampler_view))),
    ('sampler_view_destroy', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_sampler_view))),
    ('sampler_view_release', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_sampler_view))),
    ('create_surface', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_surface)), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), POINTER(struct_pipe_surface))),
    ('surface_destroy', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_surface))),
    ('buffer_map', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, c_uint, POINTER(struct_pipe_box), POINTER(POINTER(struct_pipe_transfer)))),
    ('transfer_flush_region', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_transfer), POINTER(struct_pipe_box))),
    ('buffer_unmap', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_transfer))),
    ('texture_map', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, c_uint, POINTER(struct_pipe_box), POINTER(POINTER(struct_pipe_transfer)))),
    ('texture_unmap', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_transfer))),
    ('buffer_subdata', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, c_uint, c_uint, POINTER(None))),
    ('texture_subdata', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, c_uint, POINTER(struct_pipe_box), POINTER(None), c_uint, uintptr_t)),
    ('texture_barrier', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint)),
    ('memory_barrier', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint)),
    ('resource_commit', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), c_uint, POINTER(struct_pipe_box), c_bool)),
    ('resource_release', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource))),
    ('create_video_codec', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_video_codec)), POINTER(struct_pipe_context), POINTER(struct_pipe_video_codec))),
    ('create_video_buffer', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_video_buffer)), POINTER(struct_pipe_context), POINTER(struct_pipe_video_buffer))),
    ('create_compute_state', CFUNCTYPE(UNCHECKED(POINTER(c_ubyte)), POINTER(struct_pipe_context), POINTER(struct_pipe_compute_state))),
    ('bind_compute_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('delete_compute_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None))),
    ('get_compute_state_info', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(None), POINTER(struct_pipe_compute_state_object_info))),
    ('get_compute_state_subgroup_size', CFUNCTYPE(UNCHECKED(uint32_t), POINTER(struct_pipe_context), POINTER(None), uint32_t * int(3))),
    ('set_global_binding', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, c_uint, POINTER(POINTER(struct_pipe_resource)), POINTER(POINTER(uint32_t)))),
    ('launch_grid', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_grid_info))),
    ('draw_mesh_tasks', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_grid_info))),
    ('svm_migrate', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, POINTER(POINTER(None)), POINTER(c_size_t), c_bool, c_bool)),
    ('get_sample_position', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), c_uint, c_uint, POINTER(c_float))),
    ('get_timestamp', CFUNCTYPE(UNCHECKED(uint64_t), POINTER(struct_pipe_context))),
    ('flush_resource', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource))),
    ('invalidate_resource', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_resource))),
    ('get_device_reset_status', CFUNCTYPE(UNCHECKED(enum_pipe_reset_status), POINTER(struct_pipe_context))),
    ('set_device_reset_callback', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_device_reset_callback))),
    ('dump_debug_state', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(FILE), c_uint)),
    ('set_log_context', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_u_log_context))),
    ('emit_string_marker', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), String, c_int)),
    ('generate_mipmap', CFUNCTYPE(UNCHECKED(c_bool), POINTER(struct_pipe_context), POINTER(struct_pipe_resource), enum_pipe_format, c_uint, c_uint, c_uint, c_uint)),
    ('create_texture_handle', CFUNCTYPE(UNCHECKED(uint64_t), POINTER(struct_pipe_context), POINTER(struct_pipe_sampler_view), POINTER(struct_pipe_sampler_state))),
    ('delete_texture_handle', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), uint64_t)),
    ('make_texture_handle_resident', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), uint64_t, c_bool)),
    ('create_image_handle', CFUNCTYPE(UNCHECKED(uint64_t), POINTER(struct_pipe_context), POINTER(struct_pipe_image_view))),
    ('delete_image_handle', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), uint64_t)),
    ('make_image_handle_resident', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), uint64_t, c_uint, c_bool)),
    ('callback', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), CFUNCTYPE(UNCHECKED(None), POINTER(None)), POINTER(None), c_bool)),
    ('set_context_param', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), enum_pipe_context_param, c_uint)),
    ('create_video_buffer_with_modifiers', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_video_buffer)), POINTER(struct_pipe_context), POINTER(struct_pipe_video_buffer), POINTER(uint64_t), c_uint)),
    ('video_buffer_from_handle', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_video_buffer)), POINTER(struct_pipe_context), POINTER(struct_pipe_video_buffer), POINTER(struct_winsys_handle), c_uint)),
    ('ml_subgraph_invoke', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_ml_subgraph), c_uint, POINTER(c_uint), POINTER(POINTER(None)), POINTER(c_bool))),
    ('ml_subgraph_read_output', CFUNCTYPE(UNCHECKED(None), POINTER(struct_pipe_context), POINTER(struct_pipe_ml_subgraph), c_uint, POINTER(c_uint), POINTER(POINTER(None)), POINTER(c_bool))),
    ('ml_subgraph_deserialize', CFUNCTYPE(UNCHECKED(POINTER(struct_pipe_ml_subgraph)), POINTER(struct_pipe_context), POINTER(uint8_t), c_size_t)),
]

# /home/tomeu/src/mesa/src/gallium/targets/torx/torx_device.h: 12
if _libs["torx"].has("pipe_loader_ml_probe", "cdecl"):
    pipe_loader_ml_probe = _libs["torx"].get("pipe_loader_ml_probe", "cdecl")
    pipe_loader_ml_probe.argtypes = []
    pipe_loader_ml_probe.restype = POINTER(struct_pipe_ml_device)

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 64
try:
    PIPE_MAX_ATTRIBS = 32
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 65
try:
    PIPE_MAX_CLIP_PLANES = 8
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 66
try:
    PIPE_MAX_COLOR_BUFS = 8
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 67
try:
    PIPE_MAX_CONSTANT_BUFFERS = 32
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 68
try:
    PIPE_MAX_SAMPLERS = 32
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 69
try:
    PIPE_MAX_SHADER_INPUTS = 80
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 70
try:
    PIPE_MAX_SHADER_OUTPUTS = 80
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 71
try:
    PIPE_MAX_SHADER_SAMPLER_VIEWS = 128
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 72
try:
    PIPE_MAX_SHADER_BUFFERS = 32
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 73
try:
    PIPE_MAX_SHADER_IMAGES = 64
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 74
try:
    PIPE_MAX_TEXTURE_LEVELS = 16
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 75
try:
    PIPE_MAX_SO_BUFFERS = 4
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 76
try:
    PIPE_MAX_SO_OUTPUTS = 128
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 77
try:
    PIPE_MAX_VIEWPORTS = 16
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 78
try:
    PIPE_MAX_CLIP_OR_CULL_DISTANCE_COUNT = 8
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 79
try:
    PIPE_MAX_CLIP_OR_CULL_DISTANCE_ELEMENT_COUNT = 2
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 80
try:
    PIPE_MAX_WINDOW_RECTANGLES = 8
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 81
try:
    PIPE_MAX_SAMPLE_LOCATION_GRID_SIZE = 4
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 83
try:
    PIPE_MAX_HW_ATOMIC_BUFFERS = 32
except:
    pass

# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 84
try:
    PIPE_MAX_VERTEX_STREAMS = 4
except:
    pass

nir_shader = struct_nir_shader# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 59

pipe_reference = struct_pipe_reference# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 86

pipe_rasterizer_state = struct_pipe_rasterizer_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 96

pipe_poly_stipple = struct_pipe_poly_stipple# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 234

pipe_viewport_state = struct_pipe_viewport_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 240

pipe_scissor_state = struct_pipe_scissor_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 251

pipe_clip_state = struct_pipe_clip_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 260

pipe_stream_output = struct_pipe_stream_output# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 268

pipe_stream_output_info = struct_pipe_stream_output_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 281

tgsi_token = struct_tgsi_token# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 310

pipe_shader_state = struct_pipe_shader_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 306

pipe_stencil_state = struct_pipe_stencil_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 334

pipe_depth_stencil_alpha_state = struct_pipe_depth_stencil_alpha_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 346

pipe_rt_blend_state = struct_pipe_rt_blend_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 364

pipe_blend_state = struct_pipe_blend_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 380

pipe_blend_color = struct_pipe_blend_color# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 396

pipe_stencil_ref = struct_pipe_stencil_ref# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 402

pipe_resource = struct_pipe_resource# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 557

pipe_context = struct_pipe_context# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 106

pipe_surface = struct_pipe_surface# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 411

pipe_framebuffer_state = struct_pipe_framebuffer_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 436

pipe_sampler_state = struct_pipe_sampler_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 459

pipe_tex2d_from_buf = struct_pipe_tex2d_from_buf# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 481

pipe_sampler_view = struct_pipe_sampler_view# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 492

pipe_image_view = struct_pipe_image_view# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 531

pipe_screen = struct_pipe_screen# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 600

pipe_memory_allocation = struct_pipe_memory_allocation# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 606

pipe_transfer = struct_pipe_transfer# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 611

pipe_vertex_buffer = struct_pipe_vertex_buffer# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 632

pipe_constant_buffer = struct_pipe_constant_buffer# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 648

pipe_shader_buffer = struct_pipe_shader_buffer# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 660

pipe_stream_output_target = struct_pipe_stream_output_target# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 687

pipe_vertex_element = struct_pipe_vertex_element# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 701

pipe_vertex_state = struct_pipe_vertex_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 751

pipe_draw_indirect_info = struct_pipe_draw_indirect_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 768

pipe_draw_start_count_bias = struct_pipe_draw_start_count_bias# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 819

pipe_draw_vertex_state_info = struct_pipe_draw_vertex_state_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 833

pipe_draw_info = struct_pipe_draw_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 847

pipe_blit_info = struct_pipe_blit_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 898

pipe_grid_info = struct_pipe_grid_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 937

pipe_tensor = struct_pipe_tensor# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1014

pipe_ml_operation = struct_pipe_ml_operation# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1079

pipe_ml_device = struct_pipe_ml_device# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1288

pipe_ml_subgraph = struct_pipe_ml_subgraph# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1276

pipe_compute_state = struct_pipe_compute_state# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1337

pipe_compute_state_object_info = struct_pipe_compute_state_object_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1344

pipe_device_reset_callback = struct_pipe_device_reset_callback# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1376

pipe_memory_info = struct_pipe_memory_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1392

pipe_memory_object = struct_pipe_memory_object# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1405

pipe_vm_allocation = struct_pipe_vm_allocation# /home/tomeu/src/mesa/src/gallium/include/pipe/p_state.h: 1413

pipe_fence_handle = struct_pipe_fence_handle# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 58

pipe_query = struct_pipe_query# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 61

pipe_resolve_info = struct_pipe_resolve_info# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 64

pipe_video_buffer = struct_pipe_video_buffer# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 78

pipe_video_codec = struct_pipe_video_codec# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 79

u_log_context = struct_u_log_context# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 86

u_upload_mgr = struct_u_upload_mgr# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 87

u_vbuf = struct_u_vbuf# /home/tomeu/src/mesa/src/gallium/include/pipe/p_context.h: 89

# No inserted files

# No prefix-stripping

