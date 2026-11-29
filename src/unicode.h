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

#include "unicode_width.h"

#include <cstdint>

namespace zutty
{
   namespace unicode_detail
   {
      template <std::size_t N>
      inline bool inTable (uint32_t cp, const UnicodeRange (&table) [N])
      {
         if (cp < table [0].lo || cp > table [N - 1].hi)
            return false;
         std::size_t lo = 0, hi = N - 1;
         while (lo <= hi)
         {
            std::size_t mid = (lo + hi) / 2;
            if (cp > table [mid].hi)
               lo = mid + 1;
            else if (cp < table [mid].lo)
            {
               if (mid == 0)
                  return false;
               hi = mid - 1;
            }
            else
               return true;
         }
         return false;
      }
   } // namespace unicode_detail

   /* Locale-independent replacement for wcwidth (3).
    * Returns -1 for control characters, 0 for zero-width (combining) code
    * points, 2 for wide (East Asian Wide/Fullwidth, emoji presentation)
    * and 1 for everything else.
    */
   inline int charWidth (uint32_t cp)
   {
      if (cp < 0x7f)
         return cp >= 0x20 ? 1 : (cp ? -1 : 0);
      if (cp < 0xa0)
         return -1;
      if (cp > 0x10ffff)
         return -1;
      if (unicode_detail::inTable (cp, unicodeZeroWidth))
         return 0;
      if (unicode_detail::inTable (cp, unicodeDoubleWidth))
         return 2;
      return 1;
   }

   constexpr const uint32_t Zero_Width_Joiner = 0x200d;
   constexpr const uint32_t Variation_Selector_15 = 0xfe0e; // text style
   constexpr const uint32_t Variation_Selector_16 = 0xfe0f; // emoji style

   // Unicode noncharacters (permanently reserved for internal use)
   inline bool isNonCharacter (uint32_t cp)
   {
      return (cp >= 0xfdd0 && cp <= 0xfdef) || (cp & 0xfffe) == 0xfffe;
   }

   inline bool isRegionalIndicator (uint32_t cp)
   {
      return cp >= 0x1f1e6 && cp <= 0x1f1ff;
   }

   inline bool isEmojiModifier (uint32_t cp) // skin tones
   {
      return cp >= 0x1f3fb && cp <= 0x1f3ff;
   }

   inline bool isVariationSelector (uint32_t cp)
   {
      return (cp >= 0xfe00 && cp <= 0xfe0f) || (cp >= 0xe0100 && cp <= 0xe01ef);
   }

   inline bool isTagChar (uint32_t cp) // emoji tag sequences (subdivision flags)
   {
      return cp >= 0xe0020 && cp <= 0xe007f;
   }

   // Heuristic: code points that are (or are mostly) emoji, used to prefer
   // a colour emoji font when selecting a fallback font.
   inline bool isLikelyEmoji (uint32_t cp)
   {
      return (cp >= 0x1f000 && cp <= 0x1faff) ||
             (cp >= 0x2600 && cp <= 0x27bf) ||
             (cp >= 0x2b00 && cp <= 0x2bff) ||
             (cp >= 0x2300 && cp <= 0x23ff) ||
             isRegionalIndicator (cp);
   }

} // namespace zutty
