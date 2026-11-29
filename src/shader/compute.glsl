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

#version 310 es

layout (local_size_x = 1, local_size_y = 1) in;
layout (rgba8, binding = 0) writeonly lowp uniform image2D imgOut;
layout (binding = 1) uniform lowp sampler2D atlas; // premultiplied RGBA
uniform highp int atlasSlotsPerRow;
uniform lowp ivec2 glyphSize;
uniform lowp ivec2 sizeChars;
uniform lowp vec2 ulMetrics [4]; // Per-font underlines: .x: top, .y: thickness
uniform lowp ivec3 cursorColor;
uniform lowp ivec4 cursorPos; // .xy: current; .zw: previous
uniform lowp int cursorStyle;
uniform lowp ivec4 selectRect;
uniform lowp int selectRectMode;
uniform highp ivec2 selectDamage;
uniform lowp int deltaFrame;
uniform lowp int showWraps;

struct Cell
{
   highp uint charData;
   highp uint fg;
   highp uint bg;
};

layout (std430, binding = 0) buffer CharVideoMem
{
   Cell cells [];
} vmem;

vec3 colorFromRGBu8 (in highp uint v)
{
   return vec3 (float (bitfieldExtract (v, 0, 8)),
                float (bitfieldExtract (v, 8, 8)),
                float (bitfieldExtract (v, 16, 8))) / 255.0;
}

vec3 underlinedBg (in bool underline, in vec2 ulMetrics, in int y,
                   in vec3 bg, in vec3 fg)
{
   if (!underline)
      return bg;

   float ulTop = ulMetrics.x;
   float ulThick = ulMetrics.y;
   int yStart = int (floor (ulTop));
   int yEnd = int (ceil (ulTop + ulThick));

   if (y < yStart || yEnd < y)
      return bg;

   float lumi = 1.0;
   if (y == yEnd)
      lumi = fract (ulTop + ulThick);
   if (y == yStart)
      lumi = lumi - fract (ulTop);

   return mix (bg, fg, lumi);
}

void main ()
{
   ivec2 charPos = ivec2 (gl_GlobalInvocationID.xy);
   int idx = sizeChars.x * charPos.y + charPos.x;
   Cell cell = vmem.cells [idx];

   if (deltaFrame == 1)
   {
      uint dirty = bitfieldExtract (cell.charData, 25, 1);
      if (dirty == 0u &&
          charPos != cursorPos.xy && charPos != cursorPos.zw &&
          (idx < selectDamage.x || idx >= selectDamage.y))
         return;
   }
   // clear dirty bit
   vmem.cells [idx].charData = bitfieldInsert (cell.charData, 0u, 25, 1);

   // Atlas slot: low 16 bits in charData, high 8 bits in the top byte of fg
   highp int slot = int (bitfieldExtract (cell.charData, 0, 16)) |
                    (int (bitfieldExtract (cell.fg, 24, 8)) << 16);

   uint dwidth = bitfieldExtract (cell.charData, 16, 1);
   uint dwidth_cont = bitfieldExtract (cell.charData, 17, 1);
   if (dwidth_cont == 1u) // double-width cell continuation - drawn by left half
      return;

   if (dwidth == 1u && charPos.x < sizeChars.x - 1)
   {
      // check validity (dwidth_cont marker in the cell to the right)
      if (bitfieldExtract (vmem.cells [idx + 1].charData, 17, 1) != 1u)
         dwidth = 0u;
   }
   else
      dwidth = 0u;

   uint fontIdx = bitfieldExtract (cell.charData, 18, 2);
   uint underline = bitfieldExtract (cell.charData, 20, 1);
   uint inverse = bitfieldExtract (cell.charData, 21, 1);
   uint conceal = bitfieldExtract (cell.charData, 22, 1);
   uint crossedout = bitfieldExtract (cell.charData, 23, 1);
   uint wrap = bitfieldExtract (cell.charData, 24, 1);
   uint colorGlyph = bitfieldExtract (cell.charData, 26, 1);

   ivec2 atlasPos = ivec2 (slot % atlasSlotsPerRow, slot / atlasSlotsPerRow);

   vec3 fgColor = colorFromRGBu8 (cell.fg);
   vec3 bgColor = colorFromRGBu8 (cell.bg);
   vec3 crColor = vec3 (cursorColor) / 255.0;

   if (selectRectMode == 1)
   {
      if (charPos.y >= selectRect.y && charPos.y <= selectRect.w &&
          charPos.x >= selectRect.x && charPos.x < selectRect.z)
         inverse ^= 1u;
   }
   else if ((charPos.y > selectRect.y && charPos.y < selectRect.w) ||
       (charPos.y == selectRect.y && charPos.x >= selectRect.x &&
        (charPos.y < selectRect.w || charPos.x < selectRect.z)) ||
       (charPos.y == selectRect.w && charPos.x < selectRect.z &&
        (charPos.y > selectRect.y || charPos.x > selectRect.x)))
      inverse ^= 1u;

   if (inverse == 1u)
   {
      vec3 tmp = fgColor;
      fgColor = bgColor;
      bgColor = tmp;
   }
   if (crColor == bgColor)
   {
      crColor = vec3 (1.0) - crColor;
   }
   if (charPos == cursorPos.xy && cursorStyle == 1)
   {
      fgColor = bgColor;
      bgColor = crColor;
   }

   ivec2 cellSize = glyphSize;
   if (dwidth == 1u)
      cellSize = ivec2 (2, 1) * glyphSize;

   ivec2 src = atlasPos * glyphSize;
   ivec2 dst = charPos * glyphSize;

   for (int k = 0; k < cellSize.y; k++)
   {
      vec3 ulBg = underlinedBg (underline == 1u, ulMetrics [fontIdx],
                                k, bgColor, fgColor);
      for (int j = 0; j < cellSize.x; j++)
      {
         vec4 texel = texelFetch (atlas, src + ivec2 (j, k), 0);
         vec3 color;
         if (conceal == 1u)
            color = bgColor;
         else if (colorGlyph == 1u)
            color = texel.rgb + ulBg * (1.0 - texel.a);
         else
            color = mix (ulBg, fgColor, texel.a);
         imageStore (imgOut, dst + ivec2 (j, k), vec4 (color, 1.0));
      }
   }

   if (showWraps == 1 && wrap == 1u)
   {
      vec4 pixel = vec4 (fgColor, 1.0);
      for (int k = 0; k < cellSize.y; k += 2)
      {
         imageStore (imgOut, dst + ivec2 (cellSize.x - 1, k), pixel);
      }
   }

   if (crossedout == 1u)
   {
      vec4 pixel = vec4 (fgColor, 1.0);
      for (int j = 0; j < cellSize.x; j++)
      {
         imageStore (imgOut, dst + ivec2 (j, (cellSize.y - 1) * 5 / 8), pixel);
      }
   }

   if (charPos == cursorPos.xy)
   {
      vec4 pixel = vec4 (crColor, 1.0);
      if (cursorStyle == 2)
      {
         for (int j = 0; j < cellSize.x; j++)
         {
            imageStore (imgOut, dst + ivec2 (j, 0), pixel);
            imageStore (imgOut, dst + ivec2 (j, cellSize.y - 1), pixel);
         }
         for (int k = 1; k < cellSize.y - 1; k++)
         {
            imageStore (imgOut, dst + ivec2 (0, k), pixel);
            imageStore (imgOut, dst + ivec2 (cellSize.x - 1, k), pixel);
         }
      }
      else if (cursorStyle == 3)
      {
         for (int j = 0; j < cellSize.x; j++)
         {
            imageStore (imgOut, dst + ivec2 (j, cellSize.y - 2), pixel);
            imageStore (imgOut, dst + ivec2 (j, cellSize.y - 1), pixel);
         }
      }
      else if (cursorStyle == 4)
      {
         for (int k = 0; k < cellSize.y; k++)
         {
            imageStore (imgOut, dst + ivec2 (0, k), pixel);
            imageStore (imgOut, dst + ivec2 (1, k), pixel);
         }
      }
   }
}
