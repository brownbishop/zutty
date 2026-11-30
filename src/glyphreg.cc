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

#include "glyphreg.h"
#include "log.h"
#include "utf8.h"

namespace zutty
{
   // Definitions of ODR-used static constexpr members (required in C++14)
   constexpr uint32_t GlyphRegistry::First_Id;
   constexpr uint32_t GlyphRegistry::Max_Id;

   GlyphRegistry&
   GlyphRegistry::instance ()
   {
      static GlyphRegistry registry;
      return registry;
   }

   uint32_t
   GlyphRegistry::intern (const std::u32string& cps)
   {
      if (cps.empty ())
         return ' ';
      if (cps.size () == 1)
         return cps [0];

      std::lock_guard <std::mutex> lk (mx);
      auto it = clusters.find (cps);
      if (it != clusters.end ())
         return it->second;

      uint32_t id = allocEntry ();
      if (!id)
         return Unicode_Replacement_Character;

      Entry& e = entries [id - First_Id];
      e.kind = Kind::Cluster;
      e.cps = cps;
      clusters [cps] = id;
      return id;
   }

   uint32_t
   GlyphRegistry::append (uint32_t id, uint32_t cp)
   {
      std::u32string cps = codePoints (id);
      if (cps.empty () || cps.size () >= 32) // tile, or unreasonably long
         return id;
      cps.push_back (cp);
      return intern (cps);
   }

   uint32_t
   GlyphRegistry::addTile (const Image::Ptr& image,
                           uint16_t tileX, uint16_t tileY)
   {
      std::lock_guard <std::mutex> lk (mx);
      uint32_t id = allocEntry ();
      if (!id)
         return ' ';

      Entry& e = entries [id - First_Id];
      e.kind = Kind::Tile;
      e.image = image;
      e.tileX = tileX;
      e.tileY = tileY;
      ++nTiles;
      return id;
   }

   GlyphRegistry::Info
   GlyphRegistry::lookup (uint32_t id) const
   {
      Info info;
      if (id < First_Id)
      {
         info.kind = Kind::CodePoint;
         info.cps = std::u32string (1, id);
         return info;
      }

      std::lock_guard <std::mutex> lk (mx);
      const Entry* e = getEntry (id);
      if (!e)
         return info;

      info.kind = e->kind;
      info.gen = e->gen;
      info.cps = e->cps;
      info.image = e->image;
      info.tileX = e->tileX;
      info.tileY = e->tileY;
      return info;
   }

   std::u32string
   GlyphRegistry::codePoints (uint32_t id) const
   {
      if (id < First_Id)
         return std::u32string (1, id);

      std::lock_guard <std::mutex> lk (mx);
      const Entry* e = getEntry (id);
      if (!e || e->kind != Kind::Cluster)
         return std::u32string ();
      return e->cps;
   }

   uint32_t
   GlyphRegistry::baseCodePoint (uint32_t id) const
   {
      if (id < First_Id)
         return id;

      std::lock_guard <std::mutex> lk (mx);
      const Entry* e = getEntry (id);
      if (!e || e->kind != Kind::Cluster || e->cps.empty ())
         return 0;
      return e->cps [0];
   }

   bool
   GlyphRegistry::isTile (uint32_t id) const
   {
      if (id < First_Id)
         return false;

      std::lock_guard <std::mutex> lk (mx);
      const Entry* e = getEntry (id);
      return e && e->kind == Kind::Tile;
   }

   uint32_t
   GlyphRegistry::genOf (uint32_t id) const
   {
      if (id < First_Id)
         return 0;

      std::lock_guard <std::mutex> lk (mx);
      const Entry* e = getEntry (id);
      return e ? e->gen : 0;
   }

   std::size_t
   GlyphRegistry::tileCount () const
   {
      std::lock_guard <std::mutex> lk (mx);
      return nTiles;
   }

   void
   GlyphRegistry::releaseTilesExcept (const std::unordered_set <uint32_t>& live)
   {
      std::lock_guard <std::mutex> lk (mx);
      std::size_t released = 0;
      for (std::size_t k = 0; k < entries.size (); ++k)
      {
         Entry& e = entries [k];
         uint32_t id = First_Id + k;
         if (e.kind == Kind::Tile && live.find (id) == live.end ())
         {
            e.kind = Kind::Invalid;
            e.image = nullptr;
            ++e.gen;
            freeIds.push_back (id);
            --nTiles;
            ++released;
         }
      }
      logT << "GlyphRegistry: released " << released << " image tiles, "
           << nTiles << " remain" << std::endl;
   }

   // private methods

   uint32_t
   GlyphRegistry::allocEntry ()
   {
      if (!freeIds.empty ())
      {
         uint32_t id = freeIds.back ();
         freeIds.pop_back ();
         return id;
      }

      uint32_t id = First_Id + entries.size ();
      if (id > Max_Id)
      {
         logW << "GlyphRegistry: out of glyph ids" << std::endl;
         return 0;
      }
      entries.emplace_back ();
      return id;
   }

   const GlyphRegistry::Entry*
   GlyphRegistry::getEntry (uint32_t id) const
   {
      if (id < First_Id || id - First_Id >= entries.size ())
         return nullptr;
      return &entries [id - First_Id];
   }

} // namespace zutty
