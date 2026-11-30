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

#include "fontpack.h"
#include "log.h"
#include "options.h"

#include <fontconfig/fontconfig.h>

#include <ftw.h>
//#include <stdio.h> // DEBUG
#include <string.h>
#include <strings.h>

namespace
{
   struct SearchState
   {
      // input
      const char* fontname = nullptr;
      size_t fontnamelen = 0;

      // output
      int level = 0;
      std::string ext;
      std::string regular;
      std::string bold;
      std::string italic;
      std::string boldItalic;
   };
   SearchState sstate;

   int
   saveCandidate (const char* fpath, const char* ext, int level,
                  const char* variant, std::string& dest)
   {
      logT << variant << ": " << fpath << std::endl;
      if (sstate.ext != "" && sstate.ext != ext)
      {
         logT << "Rejecting candidate because its extension: '" << ext
              << "' does not match the other(s): '" << sstate.ext << "'"
              << std::endl;
         return 1;
      }
      dest = fpath;
      sstate.ext = ext;
      sstate.level = level;
      return 0;
   }

   int
   fontFileFilter (const char* fpath, const struct stat* sb,
                   int tflag, struct FTW* ftwbuf)
   {
      // If we have just emerged from a directory where fonts were found,
      // time to call it a day.
      if (tflag == FTW_DP &&
          sstate.level > 0 && ftwbuf->level == sstate.level - 1 &&
          sstate.regular.size () > 0)
         return 1;

      // In a less ideal case, where some candidates were found in this dir,
      // but no regular variant, clear partial results and proceed.
      if (tflag == FTW_DP &&
          sstate.level > 0 && ftwbuf->level == sstate.level - 1)
      {
         logT << "Some candidates found but no regular variant; continuing"
              << std::endl;
         sstate.level = 0;
         sstate.ext = "";
         sstate.regular = "";
         sstate.bold = "";
         sstate.italic = "";
         sstate.boldItalic = "";
         return 0;
      }

      // Filter by file type - only regular files and symlinks
      if (tflag != FTW_F && tflag != FTW_SL)
         return 0;

      // Filter by extension
      const char* fname = fpath + ftwbuf->base;
      const char* ext = strrchr (fname, '.');
      if (!ext)
         return 0;
      if (strcasecmp (ext, ".gz") == 0 && ext > fname)
         do
            --ext;
         while (ext > fname && ext [0] != '.');

      if (strcasecmp (ext, ".ttc") != 0 &&
          strcasecmp (ext, ".ttf") != 0 &&
          strcasecmp (ext, ".otf") != 0 &&
          strcasecmp (ext, ".pcf") != 0 &&
          strcasecmp (ext, ".pcf.gz") != 0)
         return 0;

      // Filter by font name
      if (strncasecmp (fname, sstate.fontname, sstate.fontnamelen) != 0)
         return 0;

      // At this point we only need to consider the mid part between font name
      // and extension. This is either matched to one of the face variants,
      // or we reject the file.
      const char* mid = fname + sstate.fontnamelen;
      size_t midlen = ext - mid;

      // Discard optional hyphen, underscore or space between name and midpart
      if (midlen > 0 &&
          (mid [0] == '-' || mid [0] == '_' || mid [0] == ' '))
      {
         ++mid;
         --midlen;
      }

      // Apply some simple heuristics to identify font variants
      if (midlen == 0 ||
          strncasecmp (mid, "R", midlen) == 0 ||
          strncasecmp (mid, "Regular", midlen) == 0)
      {
         if (saveCandidate (fpath, ext, ftwbuf->level,
                            "Regular", sstate.regular))
            return 0;
      }
      else if (strncasecmp (mid, "B", midlen) == 0 ||
               strncasecmp (mid, "Bold", midlen) == 0)
      {
         if (saveCandidate (fpath, ext, ftwbuf->level,
                            "Bold", sstate.bold))
            return 0;
      }
      else if (strncasecmp (mid, "I", midlen) == 0 ||
               strncasecmp (mid, "It", midlen) == 0 ||
               strncasecmp (mid, "Italic", midlen) == 0 ||
               strncasecmp (mid, "O", midlen) == 0 ||
               strncasecmp (mid, "Ob", midlen) == 0 ||
               strncasecmp (mid, "Oblique", midlen) == 0)
      {
         if (saveCandidate (fpath, ext, ftwbuf->level,
                            "Italic", sstate.italic))
            return 0;
      }
      else if (strncasecmp (mid, "BI", midlen) == 0 ||
               strncasecmp (mid, "BoldIt", midlen) == 0 ||
               strncasecmp (mid, "BoldItalic", midlen) == 0)
      {
         if (saveCandidate (fpath, ext, ftwbuf->level,
                            "BoldItalic", sstate.boldItalic))
            return 0;
      }

   #if 0
      // TODO remove the below printouts along with the include of stdio.h
      printf("%-3s %2d ",
             (tflag == FTW_D) ?   "d"   : (tflag == FTW_DNR) ? "dnr" :
             (tflag == FTW_DP) ?  "dp"  : (tflag == FTW_F) ?   "f" :
             (tflag == FTW_NS) ?  "ns"  : (tflag == FTW_SL) ?  "sl" :
             (tflag == FTW_SLN) ? "sln" : "???",
             ftwbuf->level);

      if (tflag == FTW_NS)
         printf("-------");
      else
         printf("%7jd", (intmax_t) sb->st_size);

      printf("   %-40s %d %s\n",
             fpath, ftwbuf->base, fpath + ftwbuf->base);
   #endif
      return 0;
   }

   /* Locate a font via fontconfig, for the case when the requested font
    * is not found under the font path. Fills in sstate with the files of
    * the regular, bold, italic and bold italic variants.
    */
   std::string
   fontconfigMatch (const std::string& name, int weight, int slant)
   {
      std::string ret;
      FcPattern* pat = FcNameParse ((const FcChar8*) name.c_str ());
      if (!pat)
         return ret;
      FcPatternAddInteger (pat, FC_WEIGHT, weight);
      FcPatternAddInteger (pat, FC_SLANT, slant);
      FcConfigSubstitute (nullptr, pat, FcMatchPattern);
      FcDefaultSubstitute (pat);
      FcResult res;
      FcPattern* match = FcFontMatch (nullptr, pat, &res);
      FcPatternDestroy (pat);
      if (!match)
         return ret;

      FcChar8* file = nullptr;
      int spacing = FC_PROPORTIONAL;
      int gotWeight = -1;
      int gotSlant = -1;
      FcPatternGetInteger (match, FC_SPACING, 0, &spacing);
      FcPatternGetInteger (match, FC_WEIGHT, 0, &gotWeight);
      FcPatternGetInteger (match, FC_SLANT, 0, &gotSlant);
      if (FcPatternGetString (match, FC_FILE, 0, &file) == FcResultMatch &&
          (weight == FC_WEIGHT_REGULAR || gotWeight == weight) &&
          (slant == FC_SLANT_ROMAN || gotSlant != FC_SLANT_ROMAN))
         ret = (const char*) file;
      FcPatternDestroy (match);
      return ret;
   }

   void
   fontconfigLookup (const std::string& fontname)
   {
      if (!FcInit ())
         return;

      std::string name = fontname;
      std::string regular = fontconfigMatch (name, FC_WEIGHT_REGULAR,
                                             FC_SLANT_ROMAN);
      // Only accept the match if it is a monospace font; else use the
      // system's default monospace font.
      {
         FcPattern* pat = FcNameParse ((const FcChar8*) name.c_str ());
         FcPatternAddInteger (pat, FC_SPACING, FC_MONO);
         FcConfigSubstitute (nullptr, pat, FcMatchPattern);
         FcDefaultSubstitute (pat);
         FcResult res;
         FcPattern* match = FcFontMatch (nullptr, pat, &res);
         FcPatternDestroy (pat);
         int spacing = FC_PROPORTIONAL;
         FcChar8* family = nullptr;
         if (match)
         {
            FcPatternGetInteger (match, FC_SPACING, 0, &spacing);
            FcPatternGetString (match, FC_FAMILY, 0, &family);
            if (spacing < FC_MONO)
               name = "monospace";
            else if (family)
               name = (const char*) family;
            FcPatternDestroy (match);
         }
      }

      regular = fontconfigMatch (name, FC_WEIGHT_REGULAR, FC_SLANT_ROMAN);
      if (regular.empty ())
         return;

      logW << "Font '" << fontname << "' not found under font path; "
           << "using '" << name << "' via fontconfig: " << regular
           << std::endl;

      sstate.regular = regular;
      sstate.bold = fontconfigMatch (name, FC_WEIGHT_BOLD, FC_SLANT_ROMAN);
      sstate.italic = fontconfigMatch (name, FC_WEIGHT_REGULAR,
                                       FC_SLANT_ITALIC);
      sstate.boldItalic = fontconfigMatch (name, FC_WEIGHT_BOLD,
                                           FC_SLANT_ITALIC);
      for (auto* v: {&sstate.bold, &sstate.italic, &sstate.boldItalic})
         if (*v == regular)
            v->clear ();
   }

} // namespace

namespace zutty
{
   Fontpack::Fontpack (const std::string& fontpath,
                       const std::string& fontname,
                       const std::string& dwfontname)
   {
      logT << "Fontpack: fontpath=" << fontpath
           << "; fontname=" << fontname
           << "; dwfontname=" << dwfontname
           << std::endl;

      // Look for & initialize the regular font (with variants)

      sstate.fontname = fontname.data ();
      sstate.fontnamelen = fontname.size ();

      size_t pos = 0;
      size_t nextpos = 0;
      do
      {
         nextpos = fontpath.find (':', pos);
         size_t len = (nextpos == std::string::npos)
                    ? std::string::npos
                    : nextpos - pos;

         std::string fontpath1 = fontpath.substr (pos, len);
         logT << "Looking for candidates under " << fontpath1 << std::endl;
         pos = nextpos + 1;

         int flags = FTW_DEPTH;
         if (nftw (fontpath1.c_str (), fontFileFilter, 32, flags) == -1)
         {
            SYS_WARN ("Cannot walk file tree at ", fontpath1);
         }

      } while (!sstate.regular.size () && nextpos != std::string::npos);

      if (! sstate.regular.size () && opts.fontFallback)
         fontconfigLookup (fontname);

      if (! sstate.regular.size ())
      {
         logE << "No Regular variant of the requested font '" << fontname
              << "' could be identified." << std::endl;
         throw std::runtime_error (std::string ("No suitable files for '") +
                                   fontname + "' found!");
      }

      fontRegular = std::make_unique <Font> (sstate.regular);
      px = fontRegular->getPx ();
      py = fontRegular->getPy ();
      baseline = fontRegular->getBaseline ();

      fontBold = loadVariant (sstate.bold, "bold");
      fontItalic = loadVariant (sstate.italic, "italic");
      fontBoldItalic = loadVariant (sstate.boldItalic, "boldItalic");

      // Initialize the underline metrics

      for (int k = 0; k < 4; ++k)
      {
         const Font* f = getStyle (k);
         if (!f)
            f = fontRegular.get ();
         ulMetrics [2 * k] = f->getUlTop ();
         ulMetrics [2 * k + 1] = f->getUlThick ();
      }

      // Look for & initialize the double-width font

      sstate.level = 0;
      sstate.ext = "";
      sstate.regular = "";
      sstate.bold = "";
      sstate.italic = "";
      sstate.boldItalic = "";

      sstate.fontname = dwfontname.data ();
      sstate.fontnamelen = dwfontname.size ();

      pos = 0;
      nextpos = 0;
      do
      {
         nextpos = fontpath.find (':', pos);
         size_t len = (nextpos == std::string::npos)
                    ? std::string::npos
                    : nextpos - pos;

         std::string fontpath1 = fontpath.substr (pos, len);
         logT << "Looking for double-width candidates under " << fontpath1
              << std::endl;
         pos = nextpos + 1;

         int flags = FTW_DEPTH;
         if (nftw (fontpath1.c_str (), fontFileFilter, 32, flags) == -1)
         {
            SYS_WARN ("Cannot walk file tree at ", fontpath1);
         }

      } while (!sstate.regular.size () && nextpos != std::string::npos);

      try
      {
         if (sstate.regular.size ())
            fontDoubleWidth = std::make_unique <Font> (sstate.regular);
         else if (dwfontname != "")
         {
            logI << "Failed to locate requested double-width font: "
                 << dwfontname << std::endl;
         }
      }
      catch (const std::runtime_error& e)
      {
         fontDoubleWidth = nullptr;
         logW << "Failed to load double-width font: " << e.what () << std::endl;
      }
   }


   Fontpack::~Fontpack ()
   {
      if (fcFallbackSet)
         FcFontSetDestroy (static_cast <FcFontSet*> (fcFallbackSet));
   }

   Font*
   Fontpack::getStyle (int style) const
   {
      switch (style)
      {
      case 0: return fontRegular.get ();
      case 1: return fontBold.get ();
      case 2: return fontItalic.get ();
      case 3: return fontBoldItalic.get ();
      default: return nullptr;
      }
   }

   Font*
   Fontpack::getEmoji ()
   {
      if (emojiLookupDone)
         return fontEmoji;
      emojiLookupDone = true;

      if (!opts.fontFallback || !opts.emojifont || !*opts.emojifont)
         return nullptr;

      if (!FcInit ())
         return nullptr;

      FcPattern* pat = FcNameParse ((const FcChar8*) opts.emojifont);
      if (!pat)
         return nullptr;
      FcPatternAddBool (pat, FC_COLOR, FcTrue);
      FcConfigSubstitute (nullptr, pat, FcMatchPattern);
      FcDefaultSubstitute (pat);

      FcResult res;
      FcPattern* match = FcFontMatch (nullptr, pat, &res);
      FcPatternDestroy (pat);
      if (!match)
         return nullptr;

      FcChar8* file = nullptr;
      int index = 0;
      FcBool color = FcFalse;
      FcPatternGetBool (match, FC_COLOR, 0, &color);
      if (FcPatternGetString (match, FC_FILE, 0, &file) == FcResultMatch)
      {
         FcPatternGetInteger (match, FC_INDEX, 0, &index);
         if (color)
            fontEmoji = loadFallback ((const char*) file, index);
         else
            logI << "No colour emoji font found (best match: " << file
                 << ")" << std::endl;
      }
      FcPatternDestroy (match);
      return fontEmoji;
   }

   Font*
   Fontpack::getFallback (uint32_t cp)
   {
      auto it = fallbackByCp.find (cp);
      if (it != fallbackByCp.end ())
         return it->second;

      Font* result = nullptr;

      if (opts.fontFallback && !fcFallbackInit)
      {
         fcFallbackInit = true;
         if (FcInit ())
         {
            FcPattern* pat = FcPatternCreate ();
            FcPatternAddString (pat, FC_FAMILY,
               (const FcChar8*) fontRegular->getFace ()->family_name);
            FcPatternAddString (pat, FC_FAMILY, (const FcChar8*) "monospace");
            FcConfigSubstitute (nullptr, pat, FcMatchPattern);
            FcDefaultSubstitute (pat);
            FcResult res;
            fcFallbackSet = FcFontSort (nullptr, pat, FcFalse, nullptr, &res);
            FcPatternDestroy (pat);
         }
      }

      FcFontSet* fs = static_cast <FcFontSet*> (fcFallbackSet);
      for (int k = 0; fs && k < fs->nfont && !result; ++k)
      {
         FcPattern* font = fs->fonts [k];
         FcCharSet* cs = nullptr;
         if (FcPatternGetCharSet (font, FC_CHARSET, 0, &cs) != FcResultMatch ||
             !FcCharSetHasChar (cs, cp))
            continue;

         FcChar8* file = nullptr;
         int index = 0;
         if (FcPatternGetString (font, FC_FILE, 0, &file) != FcResultMatch)
            continue;
         FcPatternGetInteger (font, FC_INDEX, 0, &index);

         Font* f = loadFallback ((const char*) file, index);
         if (f && f->hasGlyph (cp))
            result = f;
      }

      fallbackByCp [cp] = result;
      return result;
   }

   // private methods

   Font*
   Fontpack::loadFallback (const std::string& file, int index)
   {
      const std::string key = file + ":" + std::to_string (index);
      auto it = fallbackFonts.find (key);
      if (it != fallbackFonts.end ())
         return it->second.get ();

      std::unique_ptr <Font> font;
      try
      {
         font = std::make_unique <Font> (file, index);
      }
      catch (const std::exception& e)
      {
         logW << "Failed to load fallback font: " << e.what () << std::endl;
      }
      Font* ret = font.get ();
      fallbackFonts [key] = std::move (font);
      return ret;
   }

   std::unique_ptr <Font>
   Fontpack::loadVariant (const std::string& file, const char* variant)
   {
      if (file.empty ())
         return nullptr;

      try
      {
         auto font = std::make_unique <Font> (file);
         if (!font->isScalable () &&
             (font->getPx () != px || font->getPy () != py))
         {
            logW << "Ignoring " << variant << " variant: size mismatch, "
                 << "expected " << px << "x" << py << ", got "
                 << font->getPx () << "x" << font->getPy () << std::endl;
            return nullptr;
         }
         return font;
      }
      catch (const std::runtime_error& e)
      {
         logW << "Failed to load " << variant << " variant: " << e.what ()
              << std::endl;
         return nullptr;
      }
   }

} // namespace zutty
