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

#include "sixel.h"
#include "log.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
   inline uint32_t
   packRGB (int r, int g, int b)
   {
      return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) |
             (0xffu << 24);
   }

   inline uint32_t
   packPercent (int r, int g, int b)
   {
      auto conv = [] (int v)
      {
         return (std::min (100, std::max (0, v)) * 255 + 50) / 100;
      };
      return packRGB (conv (r), conv (g), conv (b));
   }

   // DEC HLS: hue 0..360 (0 = blue, 120 = red, 240 = green),
   // lightness and saturation 0..100
   uint32_t
   hlsToRGB (int h, int l, int s)
   {
      double H = std::fmod (h + 240, 360) / 360.0;
      double L = std::min (100, std::max (0, l)) / 100.0;
      double S = std::min (100, std::max (0, s)) / 100.0;
      if (S == 0)
         return packPercent (l, l, l);

      double q = L < 0.5 ? L * (1 + S) : L + S - L * S;
      double p = 2 * L - q;
      auto hue = [&] (double t)
      {
         if (t < 0) t += 1;
         if (t > 1) t -= 1;
         if (t < 1.0 / 6) return p + (q - p) * 6 * t;
         if (t < 1.0 / 2) return q;
         if (t < 2.0 / 3) return p + (q - p) * (2.0 / 3 - t) * 6;
         return p;
      };
      return packRGB (std::lround (255 * hue (H + 1.0 / 3)),
                      std::lround (255 * hue (H)),
                      std::lround (255 * hue (H - 1.0 / 3)));
   }

   // VT340 default colour palette (in percent)
   const int vt340Palette [16][3] = {
      { 0,  0,  0}, {20, 20, 80}, {80, 13, 13}, {20, 80, 20},
      {80, 20, 80}, {20, 80, 80}, {80, 80, 20}, {53, 53, 53},
      {26, 26, 26}, {33, 33, 60}, {60, 26, 26}, {33, 60, 33},
      {60, 33, 60}, {33, 60, 60}, {60, 60, 33}, {80, 80, 80},
   };

} // namespace

namespace zutty
{
   // Definitions of ODR-used static constexpr members (required in C++14)
   constexpr int SixelDecoder::Max_Color_Registers;
   constexpr uint32_t SixelDecoder::Max_Width;
   constexpr uint32_t SixelDecoder::Max_Height;

   void
   SixelDecoder::begin (int p1, int p2)
   {
      state = State::Data;
      // P2 = 1: pixels not specified keep their current (here:
      // transparent) colour; 0 or 2: they are set to the background.
      transparentBg = (p2 == 1);
      params.clear ();
      paramPending = false;

      for (int k = 0; k < Max_Color_Registers; ++k)
      {
         const int* c = vt340Palette [k % 16];
         palette [k] = packPercent (c [0], c [1], c [2]);
      }
      color = palette [0];

      pixels.clear ();
      allocW = allocH = 0;
      width = height = 0;
      rasterW = rasterH = 0;
      posX = posY = 0;
      repeat = 1;
   }

   void
   SixelDecoder::feed (unsigned char ch)
   {
      if (state != State::Data)
      {
         if ((ch >= '0' && ch <= '9') || ch == ';')
         {
            pushParam (ch);
            return;
         }
         endParams ();
      }

      if (ch >= '?' && ch <= '~')
      {
         putSixel (ch - '?');
         return;
      }

      switch (ch)
      {
      case '!': state = State::Repeat; break;
      case '"': state = State::Raster; break;
      case '#': state = State::Color; break;
      case '$': posX = 0; break;
      case '-': posX = 0; posY += 6; break;
      default: break; // ignore anything else (e.g. whitespace)
      }
   }

   Image::Ptr
   SixelDecoder::finish (uint16_t cellPx, uint16_t cellPy)
   {
      if (state != State::Data)
         endParams ();

      uint32_t w = std::min (Max_Width, std::max (width, rasterW));
      uint32_t h = std::min (Max_Height, std::max (height, rasterH));
      if (!w || !h)
         return nullptr;

      auto img = std::make_shared <Image> ();
      img->width = w;
      img->height = h;
      img->cellPx = cellPx;
      img->cellPy = cellPy;
      img->rgba.resize (4 * w * h, 0);

      /* Pixels not set by the image are left transparent, showing the
       * cell background (i.e. the terminal background colour), whether or
       * not P2 asks for them to be set to the background. Using colour
       * register 0 instead (as a VT340 would) breaks common encoders that
       * declare a raster area larger than the image data.
       */
      const uint32_t bg = 0;
      for (uint32_t y = 0; y < h; ++y)
      {
         uint8_t* dst = img->rgba.data () + 4 * w * y;
         for (uint32_t x = 0; x < w; ++x, dst += 4)
         {
            uint32_t v = (x < allocW && y < allocH)
                       ? pixels [y * allocW + x] : 0;
            if (!(v >> 24))
               v = bg;
            dst [0] = v & 0xff;
            dst [1] = (v >> 8) & 0xff;
            dst [2] = (v >> 16) & 0xff;
            dst [3] = v >> 24;
         }
      }

      pixels.clear ();
      pixels.shrink_to_fit ();
      allocW = allocH = 0;
      return img;
   }

   // private methods

   void
   SixelDecoder::pushParam (unsigned char ch)
   {
      if (!paramPending)
      {
         params.push_back (0);
         paramPending = true;
      }
      if (ch == ';')
      {
         params.push_back (0);
         return;
      }
      uint32_t& p = params.back ();
      if (p < 100000)
         p = 10 * p + (ch - '0');
   }

   void
   SixelDecoder::endParams ()
   {
      auto param = [&] (std::size_t k, uint32_t dflt)
      {
         return k < params.size () ? params [k] : dflt;
      };

      switch (state)
      {
      case State::Repeat:
         repeat = std::max (1u, param (0, 1));
         break;
      case State::Raster:
         // "Pan;Pad;Ph;Pv - aspect ratio (ignored) and image size
         rasterW = std::min (Max_Width, param (2, 0));
         rasterH = std::min (Max_Height, param (3, 0));
         break;
      case State::Color:
         defineColor ();
         break;
      default:
         break;
      }
      params.clear ();
      paramPending = false;
      state = State::Data;
   }

   void
   SixelDecoder::defineColor ()
   {
      if (params.empty ())
         return;

      const uint32_t reg = params [0] % Max_Color_Registers;
      if (params.size () >= 5)
      {
         const int pu = params [1];
         const int px = params [2];
         const int py = params [3];
         const int pz = params [4];
         if (pu == 1)
            palette [reg] = hlsToRGB (px, py, pz);
         else if (pu == 2)
            palette [reg] = packPercent (px, py, pz);
      }
      color = palette [reg];
   }

   void
   SixelDecoder::putSixel (unsigned char bits)
   {
      const uint32_t n = repeat;
      repeat = 1;

      if (bits && ensureSize (posX + n, posY + 6))
      {
         const uint32_t xEnd = std::min (posX + n, allocW);
         for (int b = 0; b < 6; ++b)
         {
            if (!(bits & (1 << b)))
               continue;
            const uint32_t y = posY + b;
            if (y >= allocH)
               break;
            uint32_t* row = pixels.data () + y * allocW;
            for (uint32_t x = posX; x < xEnd; ++x)
               row [x] = color;
            height = std::max (height, y + 1);
         }
         width = std::max (width, xEnd);
      }
      posX += n;
   }

   bool
   SixelDecoder::ensureSize (uint32_t w, uint32_t h)
   {
      w = std::min (w, Max_Width);
      h = std::min (h, Max_Height);
      if (posX >= Max_Width || posY >= Max_Height)
         return false;
      if (w <= allocW && h <= allocH)
         return true;

      uint32_t newW = std::max (allocW, 64u);
      uint32_t newH = std::max (allocH, 64u);
      while (newW < w) newW *= 2;
      while (newH < h) newH *= 2;
      newW = std::min (newW, std::max (Max_Width, w));
      newH = std::min (newH, std::max (Max_Height, h));
      newW = std::max (newW, std::min (rasterW, Max_Width));
      newH = std::max (newH, std::min (rasterH + 6, Max_Height));

      std::vector <uint32_t> np (newW * newH, 0);
      for (uint32_t y = 0; y < allocH; ++y)
         memcpy (np.data () + y * newW, pixels.data () + y * allocW,
                 allocW * sizeof (uint32_t));
      pixels.swap (np);
      allocW = newW;
      allocH = newH;
      return true;
   }

} // namespace zutty
