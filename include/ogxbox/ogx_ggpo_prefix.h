/* Force-included before every GGPO-X file on the original Xbox (Makefile.ogxbox): the socket
 * names (ogx_net.h) and the standard headers first, so the renames below reach GGPO-X only.
 * CreateDirectoryA: nxdk's libc++ brings <windows.h>'s own, and GGPO-X's POSIX layer
 * (platform_linux.h) declares another -- its synctest call would be ambiguous. */
#include "ogx_net.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <climits>
#include <cstdarg>
#include <stdexcept>
#include <string>
#include <memory>
#include <utility>
#include <type_traits>
#include <vector>
#include <functional>
#include <algorithm>
#define CreateDirectoryA ogx_ggpo_CreateDirectoryA
