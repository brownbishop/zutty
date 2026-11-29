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

#include "glyphreg.h"

#include <cstdint>
#include <vector>

namespace zutty
{
   /* Incremental decoder for DEC Sixel graphics.
    *
    * Usage: begin () with the DCS parameters, feed () each data byte
    * (everything between the final 'q' and the String Terminator), then
    * finish () to obtain the decoded image.
    */
   class SixelDecoder
   {
   public:
      static constexpr int Max_Color_Registers = 1024;
      static constexpr uint32_t Max_Width = 4096;
      static constexpr uint32_t Max_Height = 4096;

      void begin (int p1, int p2);
      void feed (unsigned char ch);
      Image::Ptr finish (uint16_t cellPx, uint16_t cellPy);

   private:
      enum class State: uint8_t
      {
         Data, Repeat, Raster, Color
      };

      State state = State::Data;
      bool transparentBg = true;
      std::vector <uint32_t> params;
      bool paramPending = false;

      uint32_t palette [Max_Color_Registers];
      uint32_t color = 0; // current colour (RGBA, packed little-endian)

      // pixel buffer, grown on demand
      std::vector <uint32_t> pixels;
      uint32_t allocW = 0;
      uint32_t allocH = 0;
      uint32_t width = 0;  // extent of image data so far
      uint32_t height = 0;
      uint32_t rasterW = 0; // size declared by raster attributes
      uint32_t rasterH = 0;

      uint32_t posX = 0;
      uint32_t posY = 0;  // top row of the current sixel band
      uint32_t repeat = 1;

      void pushParam (unsigned char ch);
      void endParams ();
      void defineColor ();
      void putSixel (unsigned char bits);
      bool ensureSize (uint32_t w, uint32_t h);
   };

} // namespace zutty
