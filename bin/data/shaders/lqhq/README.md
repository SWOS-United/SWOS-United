# LQ2x, LQ3x, HQ2x, HQ3x

VIDEO OPTIONS' FILTER LQ2X, LQ3X, HQ2X and HQ3X (`src/pixel_filter.c`; the presets `../lq2x.slangp`
... `../hq3x.slangp`).

| File | What | Author | Licence |
|---|---|---|---|
| lq2x.png, lq3x.png | the LQ filters' rules | Andrea Mazzoleni (AdvanceMAME) | GPL 2 or later |
| hq2x.png, hq3x.png | the HQ filters' rules | Maxim Stepin (hq2x, hq3x); this form of them Andrea Mazzoleni (AdvanceMAME) | GPL 2 or later |
| lqhq.slang | the filter: one pass, the rules read from a table | SWOS United | the game's |
| resize.slang | the result to the window's size, its pixels kept sharp | SWOS United | the game's |

The rules as AdvanceMAME has them, C, are in `scripts/lqhq/` of the game's source;
`scripts/make_lqhq_tables.py` makes the tables from them.

A table has a block of 2x2 or 3x3 pixels for each case: across, which of the eight neighbours differ
from the pixel (bit 0 the one above left, then in reading order); down, which of the four beside it
differ from each other (1 above / right, 2 right / below, 4 below / left, 8 left / above). Each pixel
of a block says what to blend, in sixteenths, the neighbours numbered 0 to 8 in reading order (4 the
pixel itself): red = first + 9 x second, green = third + 9 x the second's share, blue = the third's
share; the first gets the rest.

LQ calls two colours different when they are not the same; HQ when they are further apart than 48, 7
or 6 in Y, U or V, as hq2x has it.
