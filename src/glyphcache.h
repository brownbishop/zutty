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

#include "charvdev.h"
#include "font.h"
#include "fontpack.h"
#include "gl.h"
#include "glyphreg.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace zutty
{
   /* On-demand glyph rasterizer and texture atlas manager.
    *
    * Cells coming from the terminal carry glyph ids (code points, or
    * references to grapheme clusters and image tiles in the GlyphRegistry).
    * Before being handed to the GPU, each cell is translated: its glyph id
    * is replaced by the index of an atlas slot holding the rendered glyph,
    * rasterizing it first if necessary.
    *
    * The atlas is an RGBA texture divided into slots of the cell size.
    * Double-width glyphs occupy two horizontally adjacent slots.
    * Glyph pixels are stored with premultiplied alpha; for monochrome
    * glyphs only the alpha channel (coverage) is used by the shader.
    *
    * All methods must be called from the render thread.
    */
   class GlyphCache: public CharVdev::CellTranslator
   {
   public:
      GlyphCache (Fontpack* fontpk, int maxTextureSize);
      ~GlyphCache ();

      void translate (CharVdev::Cell& cell) override;

      // Slots per atlas row (needed by the shader to locate slots)
      uint32_t getSlotsPerRow () const { return slotsPerRow; };

      /* Whether the cache was flushed (because the atlas was full) since
       * the last call; if so, any previously translated cells are invalid.
       */
      bool checkReset ();

      // Bind atlas texture to the given texture unit, uploading changes
      void bindTexture (GLenum textureUnit);

   private:
      struct Entry
      {
         uint32_t slot = 0;
         uint32_t gen = 0;
         bool color = false;
         bool tile = false;
      };

      Fontpack* fontpk;
      uint16_t px;
      uint16_t py;
      int baseline;
      uint32_t slotsPerRow;
      uint32_t rowsAlloc;
      uint32_t maxRows;
      uint32_t nextSlot = 1; // slot 0 is reserved for the blank glyph
      std::vector <uint8_t> shadow; // CPU copy of atlas texture data
      std::unordered_map <uint64_t, Entry> entries;

      GLuint texture = 0;
      bool textureStale = true; // needs full (re)upload
      uint32_t dirtyY0 = 0;     // pixel rows needing upload
      uint32_t dirtyY1 = 0;
      bool resetFlag = false;

      // cache for the most recently translated glyph
      uint64_t lastKey = ~0ull;
      Entry lastEntry;

      bool allocSlots (int n, uint32_t& slot);
      void reset ();
      Entry render (uint32_t id, int style, bool wide);
      void store (uint32_t slot, const Canvas& canvas);

      void renderText (const std::u32string& cps, int style, Canvas& out);
      void renderTile (const Image& image, uint16_t tx, uint16_t ty,
                       Canvas& out);
      void renderMissing (Canvas& out);
      void renderGlyphs (Font* font, const std::u32string& cps,
                         int synthStyle, Canvas& canvas,
                         int originX, int originY, int& advance);
   };

} // namespace zutty
