#ifndef DRM_IS_NOVA
#define DRM_IS_NOVA

#include "util/libdrm.h"

static inline bool
drm_fd_is_nova(int fd)
{
   drmVersionPtr ver = drmGetVersion(fd);
   if (!ver) {
      return false;
   }
   const bool is_nova = !strcmp("nova-drm", ver->name);
   drmFreeVersion(ver);
   return is_nova;
}

#endif
