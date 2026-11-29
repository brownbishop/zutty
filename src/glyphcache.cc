/* This file is part of Zutty.
 * Copyright (C) 2020 Tom Szilagyi
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * See the file LICENSE for the full license.
 */

#include "glyphcache.h"
#include "glyphreg.h"
#include "log.h"
#include "unicode.h"
#include "utf8.h"

#include FT_SYNTHESIS_H

#include <algorithm>
#include <cmath>

namespace zutty
{
   GlyphCache::GlyphCache (Fontpack* fontpk_, int maxTextureSize)
      : fontpk (fontpk_)
      , px (fontpk->getPx ())
      , py (fontpk->getPy ())
      , baseline (fontpk->getBaseline ())
   {
      if (baseline <= 0)
         baseline = fontpk->getRegular ().getAscent ();

      // Use a wide texture so that rows (and thus reallocations) are few,
      // and cap its size to limit (CPU and GPU) memory use.
      const int maxSide = std::min (maxTextureSize, 2048);
      slotsPerRow = std::max (2, maxSide / px);
      maxRows = std::max (2, std::min (maxTextureSize, 2048) / py);
      rowsAlloc = std::min (maxRows, std::max (4u, 1024 / slotsPerRow));
      shadow.resize (4 * slotsPerRow * px * rowsAlloc * py, 0);

      logT << "Glyph atlas: " << slotsPerRow << " slots per row, "
           << rowsAlloc << " rows allocated (max. " << maxRows << ")"
           << std::endl;
   }

   GlyphCache::~GlyphCache ()
   {
      if (texture)
         glDeleteTextures (1, &texture);
   }

   void
   GlyphCache::translate (CharVdev::Cell& cell)
   {
      cell.color_glyph = 0;

      if (cell.dwidth_cont)
      {
         cell.setId (0); // drawn by the left half
         return;
      }

      const uint32_t id = cell.getId ();
      const bool wide = cell.dwidth;
      if (id == ' ' && !wide)
      {
         cell.setId (0); // blank glyph
         return;
      }

      const int style = cell.bold | (cell.italic << 1);
      const uint64_t key = id | ((uint64_t)style << 24) |
                           ((uint64_t)wide << 26);

      Entry e;
      bool found = false;
      if (key == lastKey)
      {
         e = lastEntry;
         found = true;
      }
      else
      {
         auto it = entries.find (key);
         if (it != entries.end ())
         {
            e = it->second;
            found = true;
         }
      }

      if (found && e.tile && GlyphRegistry::instance ().genOf (id) != e.gen)
         found = false; // tile id has been reused for something else

      if (!found)
      {
         e = render (id, style, wide);
         entries [key] = e;
      }

      lastKey = key;
      lastEntry = e;

      cell.setId (e.slot);
      cell.color_glyph = e.color;
   }

   bool
   GlyphCache::checkReset ()
   {
      bool ret = resetFlag;
      resetFlag = false;
      return ret;
   }

   void
   GlyphCache::bindTexture (GLenum textureUnit)
   {
      const GLsizei texW = slotsPerRow * px;
      const GLsizei texH = rowsAlloc * py;

      glActiveTexture (textureUnit);
      if (!texture)
      {
         glGenTextures (1, &texture);
         textureStale = true;
      }
      glBindTexture (GL_TEXTURE_2D, texture);
      glPixelStorei (GL_UNPACK_ALIGNMENT, 4);

      if (textureStale)
      {
         glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
         glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
         glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
         glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
         glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, texW, texH, 0,
                       GL_RGBA, GL_UNSIGNED_BYTE, shadow.data ());
         glCheckError ();
         textureStale = false;
         dirtyY0 = dirtyY1 = 0;
      }
      else if (dirtyY0 < dirtyY1)
      {
         glTexSubImage2D (GL_TEXTURE_2D, 0, 0, dirtyY0,
                          texW, dirtyY1 - dirtyY0,
                          GL_RGBA, GL_UNSIGNED_BYTE,
                          shadow.data () + 4 * texW * dirtyY0);
         glCheckError ();
         dirtyY0 = dirtyY1 = 0;
      }
   }

   // private methods

   bool
   GlyphCache::allocSlots (int n, uint32_t& slot)
   {
      if ((nextSlot % slotsPerRow) + n > slotsPerRow)
         nextSlot = (nextSlot / slotsPerRow + 1) * slotsPerRow;

      while ((nextSlot + n - 1) / slotsPerRow >= rowsAlloc)
      {
         if (rowsAlloc >= maxRows)
            return false;

         rowsAlloc = std::min (maxRows, 2 * rowsAlloc);
         shadow.resize (4 * slotsPerRow * px * rowsAlloc * py, 0);
         textureStale = true;
         logT << "Glyph atlas: grown to " << rowsAlloc << " rows"
              << std::endl;
      }

      slot = nextSlot;
      nextSlot += n;
      return true;
   }

   void
   GlyphCache::reset ()
   {
      logI << "Glyph atlas full, flushing cache" << std::endl;
      entries.clear ();
      lastKey = ~0ull;
      nextSlot = 1;
      std::fill (shadow.begin (), shadow.end (), 0);
      textureStale = true;
      resetFlag = true;
   }

   GlyphCache::Entry
   GlyphCache::render (uint32_t id, int style, bool wide)
   {
      Entry e;
      const int nSlots = wide ? 2 : 1;
      if (!allocSlots (nSlots, e.slot))
      {
         reset ();
         if (!allocSlots (nSlots, e.slot))
            return e; // cannot happen unless atlas is tiny
      }

      Canvas canvas (nSlots * px, py);
      const auto info = GlyphRegistry::instance ().lookup (id);
      switch (info.kind)
      {
      case GlyphRegistry::Kind::CodePoint:
      case GlyphRegistry::Kind::Cluster:
         renderText (info.cps, style, canvas);
         break;
      case GlyphRegistry::Kind::Tile:
         renderTile (*info.image, info.tileX, info.tileY, canvas);
         e.tile = true;
         e.gen = info.gen;
         break;
      default:
         break; // stale id: blank
      }

      e.color = canvas.color;
      store (e.slot, canvas);
      return e;
   }

   void
   GlyphCache::store (uint32_t slot, const Canvas& canvas)
   {
      const uint32_t texW = slotsPerRow * px;
      const uint32_t x0 = (slot % slotsPerRow) * px;
      const uint32_t y0 = (slot / slotsPerRow) * py;
      const uint32_t w = std::min ((uint32_t)canvas.width, texW - x0);

      for (int y = 0; y < canvas.height && y < py; ++y)
      {
         memcpy (shadow.data () + 4 * ((y0 + y) * texW + x0),
                 canvas.at (0, y), 4 * w);
      }

      if (dirtyY0 == dirtyY1)
      {
         dirtyY0 = y0;
         dirtyY1 = y0 + py;
      }
      else
      {
         dirtyY0 = std::min (dirtyY0, y0);
         dirtyY1 = std::max (dirtyY1, y0 + py);
      }
   }

   void
   GlyphCache::renderGlyphs (Font* font, const std::u32string& cps,
                             int synthStyle, Canvas& canvas,
                             int originX, int originY, int& advance)
   {
      FT_Face face = font->getFace ();
      FT_Int32 loadFlags = FT_LOAD_DEFAULT;
      if (font->hasColor ())
         loadFlags |= FT_LOAD_COLOR;

      struct GlyphPos
      {
         uint32_t gid;
         int x, y;       // offset from pen position
         int advance;    // -1: take from loaded glyph
      };
      std::vector <GlyphPos> glyphs;

      if (cps.size () == 1)
      {
         glyphs.push_back ({FT_Get_Char_Index (face, cps [0]), 0, 0, -1});
      }
      else
      {
         hb_buffer_t* buf = hb_buffer_create ();
         hb_buffer_add_utf32 (buf, (const uint32_t*)cps.data (), cps.size (),
                              0, cps.size ());
         hb_buffer_guess_segment_properties (buf);
         hb_shape (font->getHbFont (), buf, nullptr, 0);

         unsigned int n = 0;
         hb_glyph_info_t* info = hb_buffer_get_glyph_infos (buf, &n);
         hb_glyph_position_t* pos = hb_buffer_get_glyph_positions (buf, &n);
         for (unsigned int k = 0; k < n; ++k)
         {
            glyphs.push_back ({info [k].codepoint,
                               (int)std::lround (pos [k].x_offset / 64.0),
                               (int)std::lround (pos [k].y_offset / 64.0),
                               (int)std::lround (pos [k].x_advance / 64.0)});
         }
         hb_buffer_destroy (buf);
      }

      int pen = 0;
      for (const auto& g: glyphs)
      {
         if (FT_Load_Glyph (face, g.gid, loadFlags))
            continue;

         FT_GlyphSlot slot = face->glyph;
         if (slot->format == FT_GLYPH_FORMAT_OUTLINE)
         {
            if (synthStyle & 1)
               FT_GlyphSlot_Embolden (slot);
            if (synthStyle & 2)
               FT_GlyphSlot_Oblique (slot);
         }
         if (slot->format != FT_GLYPH_FORMAT_BITMAP &&
             FT_Render_Glyph (slot, FT_RENDER_MODE_NORMAL))
            continue;

         canvas.blit (slot->bitmap,
                      originX + pen + g.x + slot->bitmap_left,
                      originY - g.y - slot->bitmap_top);

         pen += (g.advance >= 0) ? g.advance : (int)(slot->advance.x / 64);
      }
      advance = pen;
   }

   void
   GlyphCache::renderText (const std::u32string& cps, int style, Canvas& out)
   {
      const uint32_t base = cps [0];
      const int W = out.width;

      bool vs15 = false, vs16 = false, zwj = false, modifier = false;
      for (uint32_t cp: cps)
      {
         vs15 |= cp == Variation_Selector_15;
         vs16 |= cp == Variation_Selector_16;
         zwj |= cp == Zero_Width_Joiner;
         modifier |= isEmojiModifier (cp);
      }
      const bool emojiPresentation = !vs15 &&
         (vs16 || modifier || isRegionalIndicator (base) ||
          (isLikelyEmoji (base) && (charWidth (base) == 2 || zwj)));

      // Candidate fonts, in order of preference
      Font* const styleFont = fontpk->getStyle (style);
      Font* const regular = &fontpk->getRegular ();
      Font* const dw = fontpk->getDoubleWidth ();
      Font* font = nullptr;
      bool primary = false;
      int synth = 0;

      auto tryFont = [&] (Font* f, bool isPrimary, int synthStyle)
      {
         if (font || !f || !f->hasGlyph (base))
            return;
         font = f;
         primary = isPrimary;
         synth = synthStyle;
      };

      if (emojiPresentation)
         tryFont (fontpk->getEmoji (), false, 0);
      tryFont (styleFont, true, 0);
      tryFont (regular, true, style);
      tryFont (dw, true, style);
      if (!font)
         tryFont (fontpk->getFallback (base), false, style);
      if (!font)
         tryFont (fontpk->getEmoji (), false, 0);

      if (!font)
      {
         // Default ignorable or space-like code points are fine to be blank
         if (charWidth (base) > 0 && base != 0xa0 && base != 0x3000)
            renderMissing (out);
         return;
      }

      if (primary)
      {
         // Fonts defining the cell geometry: place glyphs exactly as the
         // font says, using its own baseline.
         int bl = font->getBaseline ();
         if (bl <= 0)
            bl = font->getAscent ();
         Canvas tmp (W, py);
         int adv = 0;
         renderGlyphs (font, cps, synth, tmp, 0, bl, adv);
         int xoff = 0;
         if (W > px && font != dw && adv > 0 && adv < W)
            xoff = (W - adv) / 2; // centre narrow glyph in wide cell
         out.drawScaled (tmp, 0, 0, W, py, xoff, 0, 1.0f);
         return;
      }

      // Fallback font: render at native size, then fit into the cell.
      const int S = font->getPixelSize ();
      auto renderNative = [&] (Canvas& tmp, int& originX, int& originY,
                               int& adv)
      {
         const int asc = font->getAscent ();
         const int desc = font->getDescent ();
         tmp = Canvas (2 * W + 4 * S + 8, 2 * (asc + desc) + 2 * S + 8);
         originX = S + 4;
         originY = S + 4 + asc;
         renderGlyphs (font, cps, synth, tmp, originX, originY, adv);
      };

      Canvas tmp;
      int originX = 0, originY = 0, adv = 0;
      renderNative (tmp, originX, originY, adv);

      int x0, y0, x1, y1;
      if (!tmp.inkBox (x0, y0, x1, y1))
         return;

      if (font->isScalable () && font->getFace ()->num_fixed_sizes == 0)
      {
         float s = 1.0f;
         if (adv > W)
            s = std::min (s, (float)W / adv);
         if (x1 - x0 > W)
            s = std::min (s, (float)W / (x1 - x0));
         if (y1 - y0 > py)
            s = std::min (s, (float)py / (y1 - y0));
         if (s < 1.0f)
         {
            font->setPixelSize (std::max (1, (int)std::floor (S * s)));
            renderNative (tmp, originX, originY, adv);
            font->resetPixelSize ();
            if (!tmp.inkBox (x0, y0, x1, y1))
               return;
         }

         // Centre the advance box (or the ink, if no sensible advance)
         int boxX0 = originX, boxW = adv;
         if (adv <= 0 || adv > W)
         {
            boxX0 = x0;
            boxW = x1 - x0;
         }
         int dx = (W - boxW) / 2 - boxX0;
         if (x0 + dx < 0)
            dx -= x0 + dx;
         if (x1 + dx > W)
            dx -= std::min (x1 + dx - W, x0 + dx);

         // Align baselines, shifting vertically as needed to fit the ink
         int dy = baseline - originY;
         if (y0 + dy < 0)
            dy -= y0 + dy;
         if (y1 + dy > py)
            dy -= std::min (y1 + dy - py, y0 + dy);

         out.drawScaled (tmp, x0, y0, x1, y1, x0 + dx, y0 + dy, 1.0f);
      }
      else
      {
         // Bitmap font (e.g. colour emoji): scale the line box to fit
         const int asc = font->getAscent ();
         const int lineH = asc + font->getDescent ();
         int boxX0 = originX, boxW = adv;
         if (adv <= 0)
         {
            boxX0 = x0;
            boxW = x1 - x0;
         }
         const float boxX1 = std::max (boxX0 + boxW, x1);
         const float bx0 = std::min (boxX0, x0);
         const float by0 = std::min (originY - asc, y0);
         const float by1 = std::max (originY - asc + lineH, y1);
         const float s = std::min ((float)W / (boxX1 - bx0),
                                   (float)py / (by1 - by0));
         const float ox = (W - (boxX1 - bx0) * s) / 2.0f;
         const float oy = (py - (by1 - by0) * s) / 2.0f;
         out.drawScaled (tmp, x0, y0, x1, y1,
                         ox + (x0 - bx0) * s, oy + (y0 - by0) * s, s);
      }
   }

   void
   GlyphCache::renderTile (const Image& image, uint16_t tx, uint16_t ty,
                           Canvas& out)
   {
      const uint32_t sx0 = tx * image.cellPx;
      const uint32_t sy0 = ty * image.cellPy;
      const int w = std::min ((int)image.cellPx, out.width);
      const int h = std::min ((int)image.cellPy, out.height);
      for (int y = 0; y < h; ++y)
      {
         if (sy0 + y >= image.height)
            break;
         for (int x = 0; x < w; ++x)
         {
            if (sx0 + x >= image.width)
               break;
            const uint8_t* s =
               image.rgba.data () + 4 * ((sy0 + y) * image.width + sx0 + x);
            uint8_t* d = out.at (x, y);
            const unsigned a = s [3];
            d [0] = (s [0] * a + 127) / 255;
            d [1] = (s [1] * a + 127) / 255;
            d [2] = (s [2] * a + 127) / 255;
            d [3] = a;
         }
      }
      out.color = true;
   }

   void
   GlyphCache::renderMissing (Canvas& out)
   {
      // Use the primary font's own missing-glyph marker, if it has one
      Font& regular = fontpk->getRegular ();
      if (out.width == px && regular.hasGlyph (Missing_Glyph_Marker))
      {
         int bl = regular.getBaseline ();
         if (bl <= 0)
            bl = regular.getAscent ();
         int adv = 0;
         renderGlyphs (&regular, std::u32string (1, Missing_Glyph_Marker),
                       0, out, 0, bl, adv);
         return;
      }

      // Hollow box, as a hint of a code point with no glyph in any font
      const int w = out.width;
      const int h = out.height;
      const uint8_t a = 0xb3; // 0.7
      for (int y = 1; y < h - 1; ++y)
         for (int x = 1; x < w - 1; ++x)
            if (x == 1 || x == w - 2 || y == 1 || y == h - 2)
            {
               uint8_t* p = out.at (x, y);
               p [0] = p [1] = p [2] = p [3] = a;
            }
   }

} // namespace zutty
