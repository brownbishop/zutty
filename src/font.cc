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

#include "font.h"
#include "log.h"
#include "options.h"

#include <hb-ft.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

namespace zutty
{
   FT_Library
   freetypeLibrary ()
   {
      static FT_Library ft = nullptr;
      if (!ft && FT_Init_FreeType (&ft))
         throw std::runtime_error ("Could not initialize FreeType library");
      return ft;
   }

   // Canvas

   bool
   Canvas::inkBox (int& x0, int& y0, int& x1, int& y1) const
   {
      x0 = width; y0 = height; x1 = 0; y1 = 0;
      for (int y = 0; y < height; ++y)
         for (int x = 0; x < width; ++x)
            if (at (x, y) [3])
            {
               x0 = std::min (x0, x);
               y0 = std::min (y0, y);
               x1 = std::max (x1, x + 1);
               y1 = std::max (y1, y + 1);
            }
      return x0 < x1 && y0 < y1;
   }

   static inline void
   blendOver (uint8_t* dst, unsigned r, unsigned g, unsigned b, unsigned a)
   {
      const unsigned ia = 255 - a;
      dst [0] = std::min (255u, r + (dst [0] * ia + 127) / 255);
      dst [1] = std::min (255u, g + (dst [1] * ia + 127) / 255);
      dst [2] = std::min (255u, b + (dst [2] * ia + 127) / 255);
      dst [3] = std::min (255u, a + (dst [3] * ia + 127) / 255);
   }

   void
   Canvas::blit (const FT_Bitmap& bmp, int dx, int dy)
   {
      for (int j = 0; j < (int)bmp.rows; ++j)
      {
         const int y = dy + j;
         if (y < 0 || y >= height)
            continue;
         const uint8_t* row = bmp.buffer + j * bmp.pitch;
         for (int k = 0; k < (int)bmp.width; ++k)
         {
            const int x = dx + k;
            if (x < 0 || x >= width)
               continue;
            unsigned r, g, b, a;
            switch (bmp.pixel_mode)
            {
            case FT_PIXEL_MODE_MONO:
               a = (row [k / 8] & (0x80 >> (k % 8))) ? 255 : 0;
               r = g = b = a;
               break;
            case FT_PIXEL_MODE_GRAY:
               a = row [k];
               if (bmp.num_grays != 256 && bmp.num_grays > 1)
                  a = a * 255 / (bmp.num_grays - 1);
               r = g = b = a;
               break;
            case FT_PIXEL_MODE_BGRA:
               b = row [4 * k];
               g = row [4 * k + 1];
               r = row [4 * k + 2];
               a = row [4 * k + 3];
               color = true;
               break;
            default:
               return;
            }
            if (a)
               blendOver (at (x, y), r, g, b, a);
         }
      }
   }

   void
   Canvas::drawScaled (const Canvas& src, int sx0, int sy0, int sx1, int sy1,
                       float dx, float dy, float scale)
   {
      if (src.color)
         color = true;

      // destination area covered
      const int tx0 = std::max (0, (int)std::floor (dx));
      const int ty0 = std::max (0, (int)std::floor (dy));
      const int tx1 = std::min (width, (int)std::ceil (dx + (sx1-sx0) * scale));
      const int ty1 = std::min (height, (int)std::ceil (dy + (sy1-sy0) * scale));

      // Box filter: each destination pixel averages the source area it covers
      for (int ty = ty0; ty < ty1; ++ty)
      {
         const float fy0 = sy0 + (ty - dy) / scale;
         const float fy1 = sy0 + (ty + 1 - dy) / scale;
         for (int tx = tx0; tx < tx1; ++tx)
         {
            const float fx0 = sx0 + (tx - dx) / scale;
            const float fx1 = sx0 + (tx + 1 - dx) / scale;
            float acc [4] = {0, 0, 0, 0};
            float wsum = 0;
            for (int sy = std::max (sy0, (int)std::floor (fy0));
                 sy < std::min (sy1, (int)std::ceil (fy1)); ++sy)
            {
               const float wy = std::min (fy1, sy + 1.0f) -
                                std::max (fy0, (float)sy);
               if (wy <= 0)
                  continue;
               for (int sx = std::max (sx0, (int)std::floor (fx0));
                    sx < std::min (sx1, (int)std::ceil (fx1)); ++sx)
               {
                  const float wx = std::min (fx1, sx + 1.0f) -
                                   std::max (fx0, (float)sx);
                  if (wx <= 0)
                     continue;
                  const float w = wx * wy;
                  const uint8_t* p = src.at (sx, sy);
                  for (int c = 0; c < 4; ++c)
                     acc [c] += w * p [c];
                  wsum += w;
               }
            }
            // Normalize by the full pixel area (not wsum), so that edges
            // partially outside the source become partially transparent.
            const float area = (fx1 - fx0) * (fy1 - fy0);
            if (wsum <= 0 || area <= 0)
               continue;
            unsigned v [4];
            for (int c = 0; c < 4; ++c)
               v [c] = std::min (255.0f, acc [c] / area + 0.5f);
            if (v [3])
               blendOver (at (tx, ty), v [0], v [1], v [2], v [3]);
         }
      }
   }

   // Font

   Font::Font (const std::string& filename_, int faceIndex)
      : filename (filename_)
   {
      logI << "Loading " << filename << std::endl;
      if (FT_New_Face (freetypeLibrary (), filename.c_str (), faceIndex, &face))
         throw std::runtime_error (std::string ("Failed to load font ") +
                                   filename);

      logT << "Family: " << face->family_name
           << "; Style: " << face->style_name
           << "; Glyphs: " << face->num_glyphs
           << "; Scalable: " << (FT_IS_SCALABLE (face) ? "yes" : "no")
           << "; Color: " << (FT_HAS_COLOR (face) ? "yes" : "no")
           << std::endl;

      if (face->num_fixed_sizes > 0)
         setupFixed ();
      else
         setupScaled ();

      initialPixelSize = pixelSize;
      hbFont = hb_ft_font_create_referenced (face);
   }

   Font::~Font ()
   {
      if (hbFont)
         hb_font_destroy (hbFont);
      if (face)
         FT_Done_Face (face);
   }

   bool
   Font::hasGlyph (uint32_t cp) const
   {
      return FT_Get_Char_Index (face, cp) != 0;
   }

   void
   Font::setPixelSize (int size)
   {
      if (!isScalable () || face->num_fixed_sizes > 0 || size == pixelSize)
         return;
      if (size < 1)
         size = 1;
      if (FT_Set_Pixel_Sizes (face, 0, size) == 0)
      {
         pixelSize = size;
         hb_ft_font_changed (hbFont);
      }
   }

   void
   Font::resetPixelSize ()
   {
      setPixelSize (initialPixelSize);
   }

   int
   Font::getAscent () const
   {
      int asc = face->size ? face->size->metrics.ascender / 64 : 0;
      return asc > 0 ? asc : pixelSize * 4 / 5;
   }

   int
   Font::getDescent () const
   {
      int desc = face->size ? -face->size->metrics.descender / 64 : 0;
      return desc > 0 ? desc : pixelSize / 5;
   }

   // private methods

   void
   Font::setupFixed ()
   {
      int bestIdx = -1;
      int bestHeightDiff = std::numeric_limits<int>::max ();
      {
         std::ostringstream oss;
         oss << "Available sizes:";
         for (int i = 0; i < face->num_fixed_sizes; ++i)
         {
            oss << " " << face->available_sizes[i].width
                << "x" << face->available_sizes[i].height;

            int diff = abs (opts.fontsize - face->available_sizes[i].height);
            if (diff < bestHeightDiff)
            {
               bestIdx = i;
               bestHeightDiff = diff;
            }
         }
         logT << oss.str () << std::endl;
      }

      if (bestHeightDiff > 1 && FT_IS_SCALABLE (face))
      {
         logT << "Size mismatch too large, fallback to rendering outlines."
              << std::endl;
         setupScaled ();
         return;
      }

      const auto& facesize = face->available_sizes [bestIdx];
      px = facesize.width;
      py = facesize.height;
      baseline = 0;
      ulTop = py - 1.0;
      ulThick = 1.0;
      pixelSize = facesize.height;

      if (FT_Select_Size (face, bestIdx))
         throw std::runtime_error ("Could not select font size");

      logI << "Glyph size " << px << "x" << py << std::endl;

      if (face->height && face->units_per_EM > 1)
      {
         // If we are loading a fixed bitmap strike of an otherwise scaled
         // font, we need the baseline as well as the underline metrics.
         double tpy_asc = opts.fontsize *
            (double)face->ascender / face->units_per_EM;
         baseline = trunc (tpy_asc);

         double utop = opts.fontsize *
            (double)face->underline_position / face->units_per_EM;
         double uthick = opts.fontsize *
            (double)face->underline_thickness / face->units_per_EM;
         ulTop = baseline - utop - uthick / 2.0;
         ulThick = uthick;
      }
      else if (face->size && face->size->metrics.ascender > 0)
      {
         baseline = face->size->metrics.ascender / 64;
      }

      logI << "Baseline " << baseline
           << ", underline top at " << ulTop << " thickness " << ulThick
           << std::endl;
   }

   void
   Font::setupScaled ()
   {
      logI << "Pixel size " << (int)opts.fontsize << std::endl;
      if (FT_Set_Pixel_Sizes (face, 0, opts.fontsize))
         throw std::runtime_error ("Could not set pixel sizes");
      pixelSize = opts.fontsize;

      double tpx = opts.fontsize *
         (double)face->max_advance_width / face->units_per_EM;
      double tpy_asc = opts.fontsize *
         (double)face->ascender / face->units_per_EM;
      double tpy_desc = opts.fontsize *
         (double)face->descender / face->units_per_EM;

      px = trunc (tpx);
      py = trunc (tpy_asc) + trunc (-tpy_desc);
      baseline = trunc (tpy_asc);
      logI << "Glyph size " << px << "x" << py << ", baseline " << baseline
           << std::endl;

      double utop = opts.fontsize *
         (double)face->underline_position / face->units_per_EM;
      double uthick = opts.fontsize *
         (double)face->underline_thickness / face->units_per_EM;
      ulTop = baseline - utop - uthick / 2.0;
      ulThick = uthick;

      logI << "Underline top at " << ulTop << " thickness " << ulThick
           << std::endl;
   }

} // namespace zutty
