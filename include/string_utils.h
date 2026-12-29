/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#ifndef STRING_UTILS_H
#define STRING_UTILS_H

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef short int16_t;
typedef int int32_t;

/* ---- String utility functions ---- */
uint16_t GetStringLength(const uint8_t *str);
int16_t StringEquals(const uint8_t *s1, const uint8_t *s2);
uint8_t *StringCopy(const uint8_t *src, uint8_t *dst);
uint8_t *StringCopyUntilChar(const uint8_t *src, uint8_t *dst, uint8_t stopChar);
/* The spaces at the start and the end of str taken off, in place; returns str. */
uint8_t *StringTrimSpaces(uint8_t *str);

/* ---- Number formatting (Chunk 100) ---- */
void Int2Pounds(uint32_t pounds, uint8_t *dst);
void Int2PoundsSigned(int32_t pounds, uint8_t *dst);
void WriteAccountBalance(int32_t delta, uint8_t *dst);
void GetBankBalance(uint8_t *dst);
void PrepareMenuForFadeIn(void);
/* Select the money symbol: dollar!=0 -> '$', else the default '£'. */
void Currency_SetDollar(int dollar);
void Currency_Apply(void);      /* the sign again for the world now played (World_Set) */
/* A career's sign (CURRENCY on the career screen; string_utils.c): 0x9C pound, 0x24 dollar, 0x9D euro. */
uint8_t     Currency_Career(void);
void        Currency_SetCareer(uint8_t sym);         /* 0: the world's default (pound / euro) */
const char *Currency_CareerName(void);               /* the save's "currency", NULL for the default */
void        Currency_SetCareerName(const char *name);
void        Currency_CareerSetField(void);

#endif
