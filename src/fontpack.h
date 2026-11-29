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

#include "font.h"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <map>
#include <string>

namespace zutty
{
   class Fontpack
   {
   public:
      /* Initialize a Fontpack by locating and loading fonts under fontpath.
       * Four styles are looked for: Regular, Bold, Italic and Bold Italic;
       * all but the first are optional. If not even a regular variant of
       * the requested font can be loaded, an exception is thrown.
       * Additionally, a double-width font with the given name is optionally
       * located and initialized.
       *
       * Glyphs not present in these fonts are looked up in fallback fonts
       * located via fontconfig (unless disabled), with a preference for a
       * colour emoji font for emoji.
       */
      Fontpack (const std::string& fontpath,
                const std::string& fontname,
                const std::string& dwfontname);

      ~Fontpack ();

      uint16_t getPx () const { return px; };
      uint16_t getPy () const { return py; };
      uint16_t getBaseline () const { return baseline; };

      const float* getUlMetrics () const { return ulMetrics; };

      Font& getRegular () const { return * fontRegular.get (); };

      /* Return the font for style index (0: Regular, 1: Bold, 2: Italic,
       * 3: BoldItalic), or nullptr if that variant is not available.
       */
      Font* getStyle (int style) const;

      Font* getDoubleWidth () const { return fontDoubleWidth.get (); };

      // Colour emoji font (located on first use); may return nullptr
      Font* getEmoji ();

      // A fallback font having a glyph for cp; may return nullptr
      Font* getFallback (uint32_t cp);

   private:
      uint16_t px = 0; // glyph width in pixels
      uint16_t py = 0; // glyph height in pixels
      uint16_t baseline = 0;
      float ulMetrics [8];
      std::unique_ptr <Font> fontRegular = nullptr;
      std::unique_ptr <Font> fontBold = nullptr;
      std::unique_ptr <Font> fontItalic = nullptr;
      std::unique_ptr <Font> fontBoldItalic = nullptr;
      std::unique_ptr <Font> fontDoubleWidth = nullptr;

      // fallback font state
      bool emojiLookupDone = false;
      Font* fontEmoji = nullptr;
      void* fcFallbackSet = nullptr; // FcFontSet*, sorted by preference
      bool fcFallbackInit = false;
      std::map <std::string, std::unique_ptr <Font>> fallbackFonts;
      std::map <uint32_t, Font*> fallbackByCp;

      Font* loadFallback (const std::string& file, int index);
      std::unique_ptr <Font> loadVariant (const std::string& file,
                                          const char* variant);
   };

} // namespace zutty
