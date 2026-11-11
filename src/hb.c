#include <X11/Xft/Xft.h>
#include <hb-ft.h>
#include <hb.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "st.h"

void hbtransformsegment(XftFont *xfont, const Glyph *string, hb_codepoint_t *codepoints, int start, int length);

hb_font_t *hbfindfont(XftFont *match);

typedef struct
{
   XftFont *match;
   hb_font_t *font;
} HbFontMatch;

#define UNSHAPED UINT32_MAX

static int hbfontslen           = 0;
static HbFontMatch *hbfontcache = NULL;

void hbunloadfonts()
{
   for (int i = 0; i < hbfontslen; i++)
   {
      hb_font_destroy(hbfontcache[i].font);
      XftUnlockFace(hbfontcache[i].match);
   }

   if (hbfontcache != NULL)
   {
      free(hbfontcache);
      hbfontcache = NULL;
   }
   hbfontslen = 0;
}

hb_font_t *hbfindfont(XftFont *match)
{
   for (int i = 0; i < hbfontslen; i++)
   {
      if (hbfontcache[i].match == match)
         return hbfontcache[i].font;
   }

   /* Font not found in cache, caching it now. */
   hbfontcache = realloc(hbfontcache, sizeof(HbFontMatch) * (hbfontslen + 1));
   /* HarfBuzz reads the cmap and GSUB tables itself, which is much faster
    * than asking FreeType for every glyph. */
   FT_Face face      = XftLockFace(match);
   hb_face_t *hbface = hb_ft_face_create_referenced(face);
   hb_font_t *font   = hb_font_create(hbface);
   hb_face_destroy(hbface);
   if (font == NULL)
      die("Failed to load Harfbuzz font.");

   hbfontcache[hbfontslen].match = match;
   hbfontcache[hbfontslen].font  = font;
   hbfontslen += 1;

   return font;
}

void hbtransform(XftGlyphFontSpec *specs, const Glyph *glyphs, size_t len, int x, int y)
{
   static hb_codepoint_t *codepoints = NULL;
   static size_t codepointscap       = 0;
   int start = 0, length = 1, gstart = 0;

   if (len > codepointscap)
   {
      codepointscap = len;
      codepoints    = xrealloc(codepoints, codepointscap * sizeof(hb_codepoint_t));
   }
   for (size_t i = 0; i < len; i++)
      codepoints[i] = UNSHAPED;

   for (int idx = 1, specidx = 1; idx < len; idx++)
   {
      if (glyphs[idx].mode & ATTR_WDUMMY)
      {
         length += 1;
         continue;
      }

      if (specs[specidx].font != specs[start].font || ATTRCMP(glyphs[gstart], glyphs[idx]) || selected(x + idx, y) != selected(x + gstart, y))
      {
         hbtransformsegment(specs[start].font, glyphs, codepoints, gstart, length);
         /* Reset the sequence. */
         length = 1;
         start  = specidx;
         gstart = idx;
      }
      else
      {
         length += 1;
      }

      specidx++;
   }

   /* EOL. */
   hbtransformsegment(specs[start].font, glyphs, codepoints, gstart, length);

   /* Apply the transformation to glyph specs. */
   for (int i = 0, specidx = 0; i < len; i++)
   {
      if (glyphs[i].mode & ATTR_WDUMMY)
         continue;
      if (glyphs[i].mode & ATTR_BOXDRAW || codepoints[i] == UNSHAPED)
      {
         specidx++;
         continue;
      }

      if (codepoints[i] != specs[specidx].glyph)
         ((Glyph *) glyphs)[i].mode |= ATTR_LIGA;

      specs[specidx++].glyph = codepoints[i];
   }
}

void hbtransformsegment(XftFont *xfont, const Glyph *string, hb_codepoint_t *codepoints, int start, int length)
{
   static hb_buffer_t *buffer = NULL;
   hb_font_t *font            = hbfindfont(xfont);
   hb_glyph_info_t *info;
   unsigned int glyphcount;
   Rune rune;
   int i;

   if (font == NULL)
      return;

   /* A run of blanks at the end of a segment keeps the glyphs it already has.
    * One blank is still shaped, so the text before it sees the same context. */
   while (length > 1 && string[start + length - 1].u == ' ' && string[start + length - 2].u == ' ')
      length--;
   if (length == 1 && string[start].u == ' ')
      return;

   for (i = 0; i < length; i++)
   {
      rune = string[start + i].u;
      if (string[start + i].mode & (ATTR_WDUMMY | ATTR_IMAGE))
         rune = 0x0020;
      codepoints[start + i] = rune;
   }

   if (buffer == NULL)
      buffer = hb_buffer_create();
   hb_buffer_clear_contents(buffer);
   hb_buffer_set_direction(buffer, HB_DIRECTION_LTR);
   hb_buffer_add_codepoints(buffer, &codepoints[start], length, 0, length);
   hb_shape(font, buffer, NULL, 0);

   /* A font that joins several characters into one glyph leaves fewer glyphs
    * than cells, and then the segment keeps the glyphs it already has. */
   info = hb_buffer_get_glyph_infos(buffer, &glyphcount);
   for (i = 0; i < length; i++)
      codepoints[start + i] = glyphcount == (unsigned int) length ? info[i].codepoint : UNSHAPED;
}
