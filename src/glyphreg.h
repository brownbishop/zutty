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

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace zutty
{
   /* An RGBA image (straight alpha, 8 bits per channel, row-major),
    * e.g. decoded from a Sixel sequence. Images are displayed by slicing
    * them into cell-sized tiles that are placed into ordinary cells.
    */
   struct Image
   {
      uint32_t width = 0;
      uint32_t height = 0;
      uint16_t cellPx = 0; // cell size the image was sliced with
      uint16_t cellPy = 0;
      std::vector <uint8_t> rgba;

      using Ptr = std::shared_ptr <const Image>;
   };

   /* The content of a terminal cell is identified by a 24-bit glyph id:
    *
    *   0x000000 .. 0x10ffff   a single Unicode code point
    *   0x110000 .. 0xffffff   an entry of the GlyphRegistry, either a
    *                          grapheme cluster (several code points, e.g.,
    *                          a base character with combining marks, or an
    *                          emoji ZWJ sequence), or a tile of an image.
    *
    * The registry is shared between the terminal (writer) and the renderer
    * (reader) threads; all public methods are thread-safe.
    */
   class GlyphRegistry
   {
   public:
      static constexpr uint32_t First_Id = 0x110000;
      static constexpr uint32_t Max_Id = 0xffffff;

      static GlyphRegistry& instance ();

      enum class Kind: uint8_t { CodePoint, Cluster, Tile, Invalid };

      struct Info
      {
         Kind kind = Kind::Invalid;
         uint32_t gen = 0;          // bumped whenever an id gets reused
         std::u32string cps;        // code points (CodePoint & Cluster)
         Image::Ptr image;          // Tile only
         uint16_t tileX = 0;        // Tile only: tile column within image
         uint16_t tileY = 0;        // Tile only: tile row within image
      };

      /* Return the id representing the given code point sequence.
       * A single code point is represented by itself.
       */
      uint32_t intern (const std::u32string& cps);

      // Append a code point to the cluster identified by id
      uint32_t append (uint32_t id, uint32_t cp);

      // Register a tile of an image
      uint32_t addTile (const Image::Ptr& image, uint16_t tileX, uint16_t tileY);

      Info lookup (uint32_t id) const;

      // Code points of id (empty for tiles)
      std::u32string codePoints (uint32_t id) const;

      // First code point of id (0 for tiles)
      uint32_t baseCodePoint (uint32_t id) const;

      bool isTile (uint32_t id) const;

      // Generation of id (changes whenever the id gets reused)
      uint32_t genOf (uint32_t id) const;

      std::size_t tileCount () const;

      /* Release all tiles not contained in the given set of live ids,
       * making their ids available for reuse.
       */
      void releaseTilesExcept (const std::unordered_set <uint32_t>& live);

   private:
      GlyphRegistry () = default;

      struct Entry
      {
         Kind kind = Kind::Invalid;
         uint32_t gen = 0;
         std::u32string cps;
         Image::Ptr image;
         uint16_t tileX = 0;
         uint16_t tileY = 0;
      };

      uint32_t allocEntry ();
      const Entry* getEntry (uint32_t id) const;

      mutable std::mutex mx;
      std::vector <Entry> entries;
      std::vector <uint32_t> freeIds;
      std::unordered_map <std::u32string, uint32_t> clusters;
      std::size_t nTiles = 0;
   };

} // namespace zutty
