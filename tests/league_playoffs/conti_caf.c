/* The African cups' places (src/world_conti.c access(), own_place): random seasons with known league tables, every
 * association of the CAF checked -- its league's places in the Champions League, its holder there once (its league
 * place its own, else one club more), the Confederation Cup's holder up when its league place is a Champions League
 * one, no club twice. ./conti_caf <spec> [seasons]; scripts/conti_caf_check.sh. */
#ifndef CONTI_FILE
#define CONTI_FILE "../../src/world_conti.c"
#endif
#include CONTI_FILE
#include <stdio.h>
#include <stdlib.h>
static unsigned seed = 12345;
static unsigned rn(unsigned n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
static unsigned char spec[1 << 16];
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    if (!f || !fread(spec, 1, sizeof spec, f)) return 2;
    const int seasons = argc > 2 ? atoi(argv[2]) : 1000, CL = 7, CC = 8;
    int bad = 0, up = 0, own2 = 0, extra = 0, guest = 0, twice = 0, missing = 0, stay = 0, count = 0;
    CT_SPEC = spec;
    parse();
    for (int s = 0; s < seasons; s++) {
        ct_finish();
        for (unsigned i = 0; i < sizeof CT_IN; i++) ((unsigned char *)&CT_IN)[i] = 0;
        CT_IN.seed = 700 + s;
        int n = 0;
        for (int a = 29; a <= 34; a++) {         /* (the CAF's associations in the world; the others' cups stay empty) */
            int ord[18], first = n;
            for (int k = 0; k < 18; k++, n++) {
                CT_IN.club[n].id = (u16)(afile[a] | k << 8); CT_IN.club[n].assoc = (u8)a;
                CT_IN.club[n].str = k < 4 ? 60000 : 1500; ord[k] = n;
            }
            for (int i = 3; i > 0; i--) { int j = rn(i + 1), x = ord[i]; ord[i] = ord[j]; ord[j] = x; }
            if (rn(3) == 0) { int j = 4 + rn(6), x = ord[0]; ord[0] = ord[j]; ord[j] = x; }   /* (a big club down) */
            for (int l = 0; l < 18; l++) CT_IN.league[a][l] = (u16)(ord[l] + 1);
            CT_IN.cup[a] = (u16)(first + rn(6) + 1);
        }
        CT_IN.nclub = (u16)n;
        u16 table[6][18];                    /* (ct_season plays the edition through and reuses CT_IN) */
        for (int a = 0; a < 6; a++) for (int l = 0; l < 18; l++) table[a][l] = CT_IN.club[CT_IN.league[29 + a][l] - 1].id;
        const u16 hl = CT_ST.hold[CL].id, hc = CT_ST.hold[CC].id;
        ct_season();
        int hlin = !hl, hcin = !hc;
        for (int i = 0; i < CT_ED.ne; i++) {
            const int w = CT_ED.e[i].id0 | CT_ED.e[i].id1 << 8, c = CT_ED.e[i].cr >> 4;
            if (CT_ED.e[i].cr == 0xFF || (c != CL && c != CC)) continue;
            if (w == hl && c == CL) hlin = 1;
            if (w == hc) hcin = 1;
            for (int j = 0; j < i; j++)
                if ((CT_ED.e[j].id0 | CT_ED.e[j].id1 << 8) == w && CT_ED.e[j].cr != 0xFF &&
                    ((CT_ED.e[j].cr >> 4) == CL || (CT_ED.e[j].cr >> 4) == CC)) { twice++; bad++; }
        }
        if (!hlin || !hcin) { missing++; bad++; }
        if ((hl & 255) == 186 || (hc & 255) == 186) guest++;     /* (186: the CAF's guest clubs) */
        for (int a = 29; a <= 34; a++) {
            int cnt[2] = {0, 0}, pl = a == 34 ? 1 : 2;       /* (a 34: one club a cup) */
            for (int i = 0; i < CT_ED.ne; i++) {
                const int c = CT_ED.e[i].cr >> 4;
                if (CT_ED.e[i].cr != 0xFF && (c == CL || c == CC) && CT_ED.e[i].id0 == afile[a]) cnt[c - CL]++;
            }
            int rl = -1, rc = -1;                            /* the holders' league places */
            for (int l = 0; l < 18; l++) {
                const u16 w = table[a - 29][l];
                if (w == hl) rl = l;
                if (w == hc) rc = l;
            }
            int wl = pl + (rl >= pl);                        /* its places, its holder's one more if not among them */
            if (cnt[0] != wl) { count++; bad++; }
            if (rl >= 0 && rl < pl) own2++;
            if (rl >= pl) extra++;
            int incl = 0, incc = 0;
            for (int i = 0; i < CT_ED.ne; i++)
                if ((CT_ED.e[i].id0 | CT_ED.e[i].id1 << 8) == hc && CT_ED.e[i].cr != 0xFF) {
                    incl |= (CT_ED.e[i].cr >> 4) == CL; incc |= (CT_ED.e[i].cr >> 4) == CC; }
            if (rc >= 0 && rc < pl && hc != hl) { if (incl && !incc) up++; else { stay++; bad++; } }
            if (cnt[1] < pl || cnt[1] > pl + (rc >= pl)) { count++; bad++; }
        }
    }
    printf("%d seasons: holder's league place its own %d, one club more %d, Confederation Cup's holder up %d, guest"
           " holders %d; wrong: kept below %d, club counts %d, twice %d, holder missing %d\n",
           seasons, own2, extra, up, guest, stay, count, twice, missing);
    return bad != 0;
}
