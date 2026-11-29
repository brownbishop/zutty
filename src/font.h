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

#pragma once

#include <ft2build.h>
#include FT_FREETYPE_H

#include <hb.h>

#include <cstdint>
#include <string>
#include <vector>

namespace zutty
{
   /* A premultiplied RGBA pixel buffer used while rasterizing glyphs. */
   struct Canvas
   {
      int width = 0;
      int height = 0;
      std::vector <uint8_t> rgba; // premultiplied alpha
      bool color = false; // contains colour (as opposed to coverage) data

      Canvas () = default;
      Canvas (int w, int h): width (w), height (h), rgba (4 * w * h, 0) {}

      uint8_t* at (int x, int y) { return rgba.data () + 4 * (y * width + x); }
      const uint8_t* at (int x, int y) const
      {
         return rgba.data () + 4 * (y * width + x);
      }

      // Bounding box of non-transparent pixels; false if fully transparent
      bool inkBox (int& x0, int& y0, int& x1, int& y1) const;

      // Composite a FreeType bitmap with its top-left corner at (dx, dy)
      void blit (const FT_Bitmap& bmp, int dx, int dy);

      // Draw src scaled by the given factor, with its top-left at (dx, dy)
      void drawScaled (const Canvas& src, int sx0, int sy0, int sx1, int sy1,
                       float dx, float dy, float scale);
   };

   /* A font face loaded via FreeType, used for on-demand glyph rendering.
    *
    * The face is sized to the configured font size (scalable fonts), or the
    * best matching fixed strike (bitmap fonts). Instances must only be used
    * from a single thread at a time.
    */
   class Font
   {
   public:
      explicit Font (const std::string& filename, int faceIndex = 0);
      ~Font ();

      Font (const Font&) = delete;
      Font& operator = (const Font&) = delete;

      const std::string& getFilename () const { return filename; };
      FT_Face getFace () const { return face; };
      hb_font_t* getHbFont () const { return hbFont; };

      bool isScalable () const { return FT_IS_SCALABLE (face); };
      bool hasColor () const { return FT_HAS_COLOR (face); };
      bool hasGlyph (uint32_t cp) const;

      /* Cell geometry implied by this font when used as primary font */
      uint16_t getPx () const { return px; };
      uint16_t getPy () const { return py; };
      uint16_t getBaseline () const { return baseline; };
      float getUlTop () const { return ulTop; };
      float getUlThick () const { return ulThick; };

      /* Current rendering size: for scalable fonts the pixel size,
       * for bitmap-only fonts the height of the selected strike.
       */
      int getPixelSize () const { return pixelSize; };

      // Set rendering size for a scalable font (no-op for bitmap fonts)
      void setPixelSize (int size);

      // Reset to the configured (initial) size
      void resetPixelSize ();

      // Ascent above baseline at the current size, in pixels
      int getAscent () const;
      // Descent below baseline at the current size, in pixels (positive)
      int getDescent () const;

   private:
      std::string filename;
      FT_Face face = nullptr;
      hb_font_t* hbFont = nullptr;
      int pixelSize = 0;
      int initialPixelSize = 0;
      uint16_t px = 0; // glyph width in pixels
      uint16_t py = 0; // glyph height in pixels
      uint16_t baseline = 0; // number of pixels above baseline
      float ulTop = 0;   // underline top from glyph top in pixels
      float ulThick = 0; // underline thickness in pixels

      void setupFixed ();
      void setupScaled ();
   };

   // Shared FreeType library instance
   FT_Library freetypeLibrary ();

} // namespace zutty
