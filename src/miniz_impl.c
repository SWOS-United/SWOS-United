/* Single translation unit that compiles miniz (third_party/miniz), with the
 * configuration in miniz_swos.h. */
#include "miniz_swos.h"
#if defined(SWOS_OGXBOX_BUILD)
/* nxdk's clang poses as MSVC (_MSC_VER), but its C library has neither
 * localtime_s nor the wide-char file API miniz's MSVC branches use: take the
 * portable branches. */
#undef _MSC_VER
#endif
#include "../third_party/miniz/miniz.c"
