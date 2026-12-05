/* enet/enet.h on the original Xbox: nxdk's target is i386-pc-win32, so _WIN32 is defined and
 * ENet would take its Winsock half (enet/win32.h), which the Xbox does not have. Its socket
 * calls go through lwIP like on a Unix (enet/unix.h; unix.c is built with -U_WIN32 too). */
#pragma push_macro("_WIN32")
#undef _WIN32
#include "../ogx_net.h"
#include_next <enet/enet.h>
#pragma pop_macro("_WIN32")
