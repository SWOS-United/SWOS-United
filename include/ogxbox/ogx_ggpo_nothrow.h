/* GGPO-X's p2p.cpp throws std::runtime_error on two impossible rollback states. nxdk builds
 * C++ without exceptions; nothing catches them on the other platforms either (the game is C),
 * so there they end the program -- here abort() does the same. p2p.cpp only (Makefile.ogxbox). */
#include "ogx_ggpo_prefix.h"
#define throw ::abort(),
