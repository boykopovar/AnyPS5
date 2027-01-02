// Derived from FreeType src/smooth/ftsmooth.c and src/raster/ftrend1.c (FreeType 2.4.12, commit cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9).
// https://github.com/freetype/freetype/blob/cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9/src/smooth/ftsmooth.c
// https://github.com/freetype/freetype/blob/cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9/src/raster/ftrend1.c
// Copyright 2000-2006, 2009-2013 by David Turner, Robert Wilhelm, and Werner Lemberg.
// Copyright 1996-2003, 2005-2013 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include <ft2build.h>
#include FT_MODULE_H
#include FT_RENDER_H
#include FT_OUTLINE_H
#include <freetype/internal/ftobjs.h>
#include <freetype/internal/ftdebug.h>

#include "LegacySpan.hpp"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <new>
#include <type_traits>
#include <unordered_map>

extern "C" {
extern const FT_Raster_Funcs legacy_ft_grays_raster;
extern const FT_Raster_Funcs legacy_ft_standard_raster;
extern const FT_Renderer_Class ft_raster5_renderer_class;
}

namespace {

constexpr long LegacyRasterPoolSize = 16384;

std::mutex gLegacyRasterPoolMutex;
std::unordered_map<FT_Renderer, unsigned char*> gLegacyRasterPools;

unsigned char* LegacyRasterPoolFor(FT_Renderer render) {
    {
        std::lock_guard lock(gLegacyRasterPoolMutex);
        const auto found = gLegacyRasterPools.find(render);
        if (found != gLegacyRasterPools.end()) return found->second;
    }
    FT_Memory memory = render->root.memory;
    unsigned char* pool = static_cast<unsigned char*>(memory->alloc(memory, LegacyRasterPoolSize));
    if (!pool) return nullptr;
    unsigned char* existing = nullptr;
    bool inserted = false;
    try {
        std::lock_guard lock(gLegacyRasterPoolMutex);
        const auto result = gLegacyRasterPools.emplace(render, pool);
        inserted = result.second;
        if (!inserted) existing = result.first->second;
    } catch (const std::bad_alloc&) {
        memory->free(memory, pool);
        return nullptr;
    }
    if (existing) {
        memory->free(memory, pool);
        return existing;
    }
    return pool;
}

void LegacyRasterPoolDone(FT_Module module) {
    unsigned char* pool = nullptr;
    {
        std::lock_guard lock(gLegacyRasterPoolMutex);
        const auto found = gLegacyRasterPools.find(reinterpret_cast<FT_Renderer>(module));
        if (found != gLegacyRasterPools.end()) {
            pool = found->second;
            gLegacyRasterPools.erase(found);
        }
    }
    if (pool) module->memory->free(module->memory, pool);
}

FT_Error LegacyRasterPoolApply(FT_Renderer render) {
    unsigned char* pool = LegacyRasterPoolFor(render);
    if (!pool) return FT_Err_Out_Of_Memory;
    render->clazz->raster_class->raster_reset(render->raster, pool, LegacyRasterPoolSize);
    return FT_Err_Ok;
}

  static FT_Error
  LegacySmoothInit( FT_Renderer  render )
  {
    (void)LegacyRasterPoolApply( render );

    return FT_Err_Ok;
  }


bool LegacyRoundSpan( FT_Pos    low,
                      FT_Pos    high,
                      FT_Int64& roundedLow,
                      FT_Int64& roundedHigh )
{
  return LegacySpan::Round<FT_Pos>( low, roundedLow ) &&
         LegacySpan::Round<FT_Pos>( high, roundedHigh );
}

bool LegacyFloorCeilSpan( FT_Pos    low,
                          FT_Pos    high,
                          FT_Int64& roundedLow,
                          FT_Int64& roundedHigh )
{
  return LegacySpan::FloorCeil<FT_Pos>( low, high, roundedLow, roundedHigh );
}

  static FT_Error
  LegacySmoothSetMode( FT_Renderer  render,
                      FT_ULong     mode_tag,
                      FT_Pointer   data )
  {
    FT_Raster_Set_Mode_Func  set_mode = render->clazz->raster_class->raster_set_mode;

    if ( !set_mode )
      return FT_Err_Ok;

    return set_mode( render->raster, mode_tag, data );
  }


  static FT_Error
  LegacySmoothTransform( FT_Renderer       render,
                       FT_GlyphSlot      slot,
                       const FT_Matrix*  matrix,
                       const FT_Vector*  delta )
  {
    FT_Error  error = FT_Err_Ok;

    if ( slot->format != render->glyph_format )
    {
      error = FT_Err_Invalid_Argument;
      goto Exit;
    }

    if ( matrix )
      FT_Outline_Transform( &slot->outline, matrix );

    if ( delta )
      FT_Outline_Translate( &slot->outline, delta->x, delta->y );

  Exit:
    return error;
  }


  static void
  LegacySmoothGetCBox( FT_Renderer   render,
                      FT_GlyphSlot  slot,
                      FT_BBox*      cbox )
  {
    FT_MEM_ZERO( cbox, sizeof ( *cbox ) );

    if ( slot->format == render->glyph_format )
      FT_Outline_Get_CBox( &slot->outline, cbox );
  }


  static FT_Error
  LegacySmoothRenderGeneric( FT_Renderer       render,
                            FT_GlyphSlot      slot,
                            FT_Render_Mode    mode,
                            const FT_Vector*  origin,
                            FT_Render_Mode    required_mode )
  {
    FT_Error     error;
    FT_Outline*  outline = NULL;
    FT_BBox      cbox;
    FT_Pos       width, height, pitch;
#ifndef FT_CONFIG_OPTION_SUBPIXEL_RENDERING
    FT_Pos       height_org, width_org;
#endif
    FT_Bitmap*   bitmap;
    FT_Memory    memory;
    FT_Int       hmul = mode == FT_RENDER_MODE_LCD;
    FT_Int       vmul = mode == FT_RENDER_MODE_LCD_V;
    FT_Pos       x_shift, y_shift, x_left, y_top;

    FT_Raster_Params  params;

    FT_Bool  have_translated_origin = FALSE;
    FT_Bool  have_outline_shifted   = FALSE;
    FT_Bool  have_buffer            = FALSE;


    if ( slot->format != render->glyph_format )
    {
      error = FT_Err_Invalid_Argument;
      goto Exit;
    }


    if ( mode != required_mode )
    {
      error = FT_Err_Cannot_Render_Glyph;
      goto Exit;
    }

    outline = &slot->outline;


    if ( origin )
    {
      FT_Outline_Translate( outline, origin->x, origin->y );
      have_translated_origin = TRUE;
    }


    FT_Outline_Get_CBox( outline, &cbox );

    {
      FT_Int64 rounded_xMin, rounded_yMin, rounded_xMax, rounded_yMax;

      if ( !LegacyFloorCeilSpan( cbox.xMin, cbox.xMax, rounded_xMin, rounded_xMax ) ||
           !LegacyFloorCeilSpan( cbox.yMin, cbox.yMax, rounded_yMin, rounded_yMax ) ||
           !LegacySpan::Shiftable<FT_Int>( rounded_xMin ) ||
           !LegacySpan::Shiftable<FT_Int>( rounded_yMin ) )
      {
        FT_ERROR(( "LegacySmoothRenderGeneric: glyph too large:"
                   " xMin = %lld, xMax = %lld, yMin = %lld, yMax = %lld\n",
                   (long long)( cbox.xMin >> 6 ), (long long)( cbox.xMax >> 6 ),
                   (long long)( cbox.yMin >> 6 ), (long long)( cbox.yMax >> 6 ) ));
        error = FT_Err_Raster_Overflow;
        goto Exit;
      }

      cbox.xMin = (FT_Pos)rounded_xMin;
      cbox.yMin = (FT_Pos)rounded_yMin;
      cbox.xMax = (FT_Pos)rounded_xMax;
      cbox.yMax = (FT_Pos)rounded_yMax;
    }

    {
      std::uint64_t width_pixels  = 0;
      std::uint64_t height_pixels = 0;

      if ( !LegacySpan::Span( cbox.xMin, cbox.xMax, width_pixels ) ||
           !LegacySpan::Span( cbox.yMin, cbox.yMax, height_pixels ) ||
           width_pixels > (std::uint64_t)FT_INT_MAX || height_pixels > (std::uint64_t)FT_INT_MAX )
      {
        error = FT_Err_Raster_Overflow;
        goto Exit;
      }

      width  = (FT_Pos)width_pixels;
      height = (FT_Pos)height_pixels;
    }

    error = LegacyRasterPoolApply( render );
    if ( error )
      goto Exit;

    bitmap = &slot->bitmap;
    memory = render->root.memory;

#ifndef FT_CONFIG_OPTION_SUBPIXEL_RENDERING
    width_org  = width;
    height_org = height;
#endif


    if ( slot->internal->flags & FT_GLYPH_OWN_BITMAP )
    {
      FT_FREE( bitmap->buffer );
      slot->internal->flags &= ~FT_GLYPH_OWN_BITMAP;
    }


    pitch = width;
    if ( hmul )
    {
      width = width * 3;
      pitch = FT_PAD_CEIL( width, 4 );
    }

    if ( vmul )
      height *= 3;

    x_shift = (FT_Int) cbox.xMin;
    y_shift = (FT_Int) cbox.yMin;
    x_left  = (FT_Int)( cbox.xMin >> 6 );
    y_top   = (FT_Int)( cbox.yMax >> 6 );

#ifdef FT_CONFIG_OPTION_SUBPIXEL_RENDERING

    if ( slot->library->lcd_filter_func )
    {
      FT_Int  extra = slot->library->lcd_extra;

      if ( hmul )
      {
        x_shift -= 64 * ( extra >> 1 );
        width   += 3 * extra;
        pitch    = FT_PAD_CEIL( width, 4 );
        x_left  -= extra >> 1;
      }

      if ( vmul )
      {
        y_shift -= 64 * ( extra >> 1 );
        height  += 3 * extra;
        y_top   += extra >> 1;
      }
    }

#endif

#if FT_UINT_MAX > 0xFFFFU



    if ( width > 0x7FFF || height > 0x7FFF )
    {
      FT_ERROR(( "LegacySmoothRenderGeneric: glyph too large: %u x %u\n",
                 width, height ));
      error = FT_Err_Raster_Overflow;
      goto Exit;
    }

#endif

    bitmap->pixel_mode = FT_PIXEL_MODE_GRAY;
    bitmap->num_grays  = 256;
    bitmap->width      = width;
    bitmap->rows       = height;
    bitmap->pitch      = pitch;


    FT_Outline_Translate( outline, -x_shift, -y_shift );
    have_outline_shifted = TRUE;

    if ( FT_ALLOC( bitmap->buffer, (FT_ULong)pitch * height ) )
      goto Exit;
    else
      have_buffer = TRUE;

    slot->internal->flags |= FT_GLYPH_OWN_BITMAP;


    params.target = bitmap;
    params.source = outline;
    params.flags  = FT_RASTER_FLAG_AA;

#ifdef FT_CONFIG_OPTION_SUBPIXEL_RENDERING


    {
      FT_Vector*  points     = outline->points;
      FT_Vector*  points_end = points + outline->n_points;
      FT_Vector*  vec;

      if ( hmul )
        for ( vec = points; vec < points_end; vec++ )
          vec->x *= 3;

      if ( vmul )
        for ( vec = points; vec < points_end; vec++ )
          vec->y *= 3;
    }


    error = render->raster_render( render->raster, &params );


    {
      FT_Vector*  points     = outline->points;
      FT_Vector*  points_end = points + outline->n_points;
      FT_Vector*  vec;

      if ( hmul )
        for ( vec = points; vec < points_end; vec++ )
          vec->x /= 3;

      if ( vmul )
        for ( vec = points; vec < points_end; vec++ )
          vec->y /= 3;
    }

    if ( error )
      goto Exit;

    if ( slot->library->lcd_filter_func )
      slot->library->lcd_filter_func( bitmap, mode, slot->library );

#else


    error = render->raster_render( render->raster, &params );
    if ( error )
      goto Exit;


    if ( hmul )
    {
      FT_Byte*  line = bitmap->buffer;
      FT_UInt   hh;

      for ( hh = height_org; hh > 0; hh--, line += pitch )
      {
        FT_UInt   xx;
        FT_Byte*  end = line + width;

        for ( xx = width_org; xx > 0; xx-- )
        {
          FT_UInt  pixel = line[xx-1];

          end[-3] = (FT_Byte)pixel;
          end[-2] = (FT_Byte)pixel;
          end[-1] = (FT_Byte)pixel;
          end    -= 3;
        }
      }
    }


    if ( vmul )
    {
      FT_Byte*  read  = bitmap->buffer + ( height - height_org ) * pitch;
      FT_Byte*  write = bitmap->buffer;
      FT_UInt   hh;

      for ( hh = height_org; hh > 0; hh-- )
      {
        ft_memcpy( write, read, pitch );
        write += pitch;

        ft_memcpy( write, read, pitch );
        write += pitch;

        ft_memcpy( write, read, pitch );
        write += pitch;
        read  += pitch;
      }
    }

#endif


    if ( x_left > FT_INT_MAX || y_top > FT_INT_MAX )
    {
      error = FT_Err_Invalid_Pixel_Size;
      goto Exit;
    }

    slot->format      = FT_GLYPH_FORMAT_BITMAP;
    slot->bitmap_left = (FT_Int)x_left;
    slot->bitmap_top  = (FT_Int)y_top;


    have_buffer = FALSE;

    error = FT_Err_Ok;

  Exit:
    if ( have_outline_shifted )
      FT_Outline_Translate( outline, x_shift, y_shift );
    if ( have_translated_origin )
      FT_Outline_Translate( outline, -origin->x, -origin->y );
    if ( have_buffer )
    {
      FT_FREE( bitmap->buffer );
      slot->internal->flags &= ~FT_GLYPH_OWN_BITMAP;
    }

    return error;
  }


  static FT_Error
  LegacySmoothRenderLcd( FT_Renderer       render,
                        FT_GlyphSlot      slot,
                        FT_Render_Mode    mode,
                        const FT_Vector*  origin )
  {
    FT_Error  error;

    error = LegacySmoothRenderGeneric( render, slot, mode, origin,
                                      FT_RENDER_MODE_LCD );
    if ( !error )
      slot->bitmap.pixel_mode = FT_PIXEL_MODE_LCD;

    return error;
  }


  static FT_Error
  LegacySmoothRenderLcdV( FT_Renderer       render,
                          FT_GlyphSlot      slot,
                          FT_Render_Mode    mode,
                          const FT_Vector*  origin )
  {
    FT_Error  error;

    error = LegacySmoothRenderGeneric( render, slot, mode, origin,
                                      FT_RENDER_MODE_LCD_V );
    if ( !error )
      slot->bitmap.pixel_mode = FT_PIXEL_MODE_LCD_V;

    return error;
  }

static FT_Error
  LegacyRaster5GuardedRender( FT_Raster                 raster,
                              const FT_Raster_Params*   params )
  {
    if ( params && ( params->flags & FT_RASTER_FLAG_DIRECT ) )
      return legacy_ft_standard_raster.raster_render( raster, params );

    if ( params && params->target )
    {
      const FT_Bitmap* target = params->target;
      const std::uint64_t width = target->width;
      const std::uint64_t rows  = target->rows;

      if ( width == 0 || rows == 0 )
        return legacy_ft_standard_raster.raster_render( raster, params );

      if ( width > 0xFFFF || rows > 0xFFFF )
        return FT_Err_Invalid_Argument;

      const bool antiAliased = ( params->flags & FT_RASTER_FLAG_AA ) != 0;
      const std::uint64_t limit = antiAliased ? 16384 : 32768;

      if ( width >= limit || rows >= limit )
        return FT_Err_Raster_Overflow;

      const std::int64_t pitch = target->pitch;
      const std::uint64_t row_bytes = antiAliased ? width : ( width + 7 ) / 8;
      const std::int64_t max_pitch = antiAliased ? 32767 : 32768;

      if ( pitch == 0 )
        return FT_Err_Invalid_Argument;

      if ( pitch < -32767 || pitch > max_pitch )
        return FT_Err_Raster_Overflow;

      const std::uint64_t magnitude = pitch < 0
          ? static_cast<std::uint64_t>( -static_cast<std::int64_t>( pitch ) )
          : static_cast<std::uint64_t>( pitch );

      if ( magnitude < row_bytes )
        return FT_Err_Invalid_Argument;
    }

    return legacy_ft_standard_raster.raster_render( raster, params );
  }

const FT_Raster_Funcs legacy_ft_raster5_guarded = {
    FT_GLYPH_FORMAT_OUTLINE,
    legacy_ft_standard_raster.raster_new,
    legacy_ft_standard_raster.raster_reset,
    legacy_ft_standard_raster.raster_set_mode,
    LegacyRaster5GuardedRender,
    legacy_ft_standard_raster.raster_done
};

static FT_Error
  LegacySmoothGuardedRender( FT_Raster                 raster,
                             const FT_Raster_Params*   params )
  {
    if ( params && params->target &&
         !( params->flags & FT_RASTER_FLAG_DIRECT ) )
    {
      const FT_Bitmap* target = params->target;
      const std::uint64_t width = target->width;
      const std::uint64_t rows  = target->rows;

      if ( width != 0 && rows != 0 )
      {
        const std::int64_t pitch = target->pitch;
        const std::uint64_t magnitude = pitch < 0
            ? static_cast<std::uint64_t>( -static_cast<std::int64_t>( pitch ) )
            : static_cast<std::uint64_t>( pitch );

        if ( pitch == 0 || magnitude < width )
          return FT_Err_Invalid_Argument;
      }
    }

    return legacy_ft_grays_raster.raster_render( raster, params );
  }

const FT_Raster_Funcs legacy_ft_grays_guarded = {
    FT_GLYPH_FORMAT_OUTLINE,
    legacy_ft_grays_raster.raster_new,
    legacy_ft_grays_raster.raster_reset,
    legacy_ft_grays_raster.raster_set_mode,
    LegacySmoothGuardedRender,
    legacy_ft_grays_raster.raster_done
};

static FT_Error
  LegacyRaster1Init( FT_Renderer  render )
  {
    (void)LegacyRasterPoolApply( render );

    return FT_Err_Ok;
  }


  static FT_Error
  LegacyRaster1SetMode( FT_Renderer  render,
                       FT_ULong     mode_tag,
                       FT_Pointer   data )
  {

    return render->clazz->raster_class->raster_set_mode( render->raster,
                                                         mode_tag,
                                                         data );
  }


  static FT_Error
  LegacyRaster1Transform( FT_Renderer       render,
                        FT_GlyphSlot      slot,
                        const FT_Matrix*  matrix,
                        const FT_Vector*  delta )
  {
    FT_Error error = FT_Err_Ok;

    if ( slot->format != render->glyph_format )
    {
      error = FT_Err_Invalid_Argument;
      goto Exit;
    }

    if ( matrix )
      FT_Outline_Transform( &slot->outline, matrix );

    if ( delta )
      FT_Outline_Translate( &slot->outline, delta->x, delta->y );

  Exit:
    return error;
  }


  static void
  LegacyRaster1GetCBox( FT_Renderer   render,
                       FT_GlyphSlot  slot,
                       FT_BBox*      cbox )
  {
    FT_MEM_ZERO( cbox, sizeof ( *cbox ) );

    if ( slot->format == render->glyph_format )
      FT_Outline_Get_CBox( &slot->outline, cbox );
  }


  static FT_Error
  LegacyRaster5Render( FT_Renderer       render,
                     FT_GlyphSlot      slot,
                     FT_Render_Mode    mode,
                     const FT_Vector*  origin )
  {
    FT_Error     error;
    FT_Outline*  outline;
    FT_BBox      cbox;
    FT_UInt      width, height, pitch;
    FT_Bitmap*   bitmap;
    FT_Memory    memory;

    FT_Raster_Params  params;
    FT_Vector         saved_origin = { 0, 0 };
    FT_Bool           have_translated_origin = FALSE;
    FT_Bool           have_buffer = FALSE;


    if ( slot->format != render->glyph_format )
    {
      error = FT_Err_Invalid_Argument;
      goto Exit;
    }


    if ( mode == FT_RENDER_MODE_MONO )
      return FT_Err_Cannot_Render_Glyph;

    outline = &slot->outline;


    if ( origin )
    {
      saved_origin = *origin;
      FT_Outline_Translate( outline, saved_origin.x, saved_origin.y );
      have_translated_origin = TRUE;
    }


    FT_Outline_Get_CBox( outline, &cbox );

    {
      FT_Int64 rounded_xMin, rounded_yMin, rounded_xMax, rounded_yMax;

      if ( !LegacyRoundSpan( cbox.xMin, cbox.xMax, rounded_xMin, rounded_xMax ) ||
           !LegacyRoundSpan( cbox.yMin, cbox.yMax, rounded_yMin, rounded_yMax ) )
      {
        error = FT_Err_Raster_Overflow;
        goto Exit;
      }

      cbox.xMin = (FT_Pos)rounded_xMin;
      cbox.yMin = (FT_Pos)rounded_yMin;
      cbox.xMax = (FT_Pos)rounded_xMax;
      cbox.yMax = (FT_Pos)rounded_yMax;
    }

    {
      std::uint64_t width_pixels  = 0;
      std::uint64_t height_pixels = 0;

      if ( !LegacySpan::Span( cbox.xMin, cbox.xMax, width_pixels ) ||
           !LegacySpan::Span( cbox.yMin, cbox.yMax, height_pixels ) )
      {
        error = FT_Err_Raster_Overflow;
        goto Exit;
      }

      const std::uint64_t limit = ( mode & FT_RENDER_MODE_MONO ) ? 32768 : 16384;

      if ( width_pixels > 0xFFFF || height_pixels > 0xFFFF )
      {
        error = FT_Err_Invalid_Argument;
        goto Exit;
      }

      if ( width_pixels >= limit || height_pixels >= limit )
      {
        error = FT_Err_Raster_Overflow;
        goto Exit;
      }

      if ( !LegacySpan::Negatable<FT_Pos>( cbox.xMin ) ||
           !LegacySpan::Negatable<FT_Pos>( cbox.yMin ) )
      {
        error = FT_Err_Raster_Overflow;
        goto Exit;
      }

      width  = (FT_UInt)width_pixels;
      height = (FT_UInt)height_pixels;
    }

    error = LegacyRasterPoolApply( render );
    if ( error )
      goto Exit;

    bitmap = &slot->bitmap;
    memory = render->root.memory;


    if ( slot->internal->flags & FT_GLYPH_OWN_BITMAP )
    {
      FT_FREE( bitmap->buffer );
      slot->internal->flags &= ~FT_GLYPH_OWN_BITMAP;
    }


    if ( !( mode & FT_RENDER_MODE_MONO ) )
    {

      pitch              = FT_PAD_CEIL( width, 4 );
      bitmap->pixel_mode = FT_PIXEL_MODE_GRAY;
      bitmap->num_grays  = 256;
    }
    else
    {
      pitch              = ( ( width + 15 ) >> 4 ) << 1;
      bitmap->pixel_mode = FT_PIXEL_MODE_MONO;
    }

    bitmap->width = width;
    bitmap->rows  = height;
    bitmap->pitch = pitch;

    if ( FT_ALLOC_MULT( bitmap->buffer, pitch, height ) )
      goto Exit;

    have_buffer = TRUE;
    slot->internal->flags |= FT_GLYPH_OWN_BITMAP;


    FT_Outline_Translate( outline, -cbox.xMin, -cbox.yMin );


    params.target = bitmap;
    params.source = outline;
    params.flags  = 0;

    if ( bitmap->pixel_mode == FT_PIXEL_MODE_GRAY )
      params.flags |= FT_RASTER_FLAG_AA;


    error = render->raster_render( render->raster, &params );

    FT_Outline_Translate( outline, cbox.xMin, cbox.yMin );

    if ( error )
      goto Exit;

    slot->format      = FT_GLYPH_FORMAT_BITMAP;
    slot->bitmap_left = (FT_Int)( cbox.xMin >> 6 );
    slot->bitmap_top  = (FT_Int)( cbox.yMax >> 6 );
    have_buffer       = FALSE;

  Exit:
    if ( have_translated_origin )
    {
      const FT_Pos undo_x = static_cast<FT_Pos>(
          -static_cast<std::make_unsigned_t<FT_Pos>>( saved_origin.x ) );
      const FT_Pos undo_y = static_cast<FT_Pos>(
          -static_cast<std::make_unsigned_t<FT_Pos>>( saved_origin.y ) );
      FT_Outline_Translate( outline, undo_x, undo_y );
    }
    if ( have_buffer )
    {
      FT_FREE( bitmap->buffer );
      slot->internal->flags &= ~FT_GLYPH_OWN_BITMAP;
    }

    return error;
  }

}

extern "C" {

FT_DEFINE_RENDERER(ft_smooth_lcd_renderer_class,
    FT_MODULE_RENDERER,
    sizeof(FT_RendererRec),
    "smooth-lcd",
    0x10000L,
    0x20000L,
    0,
    (FT_Module_Constructor)LegacySmoothInit,
    (FT_Module_Destructor)LegacyRasterPoolDone,
    (FT_Module_Requester)0,
    FT_GLYPH_FORMAT_OUTLINE,
    (FT_Renderer_RenderFunc)LegacySmoothRenderLcd,
    (FT_Renderer_TransformFunc)LegacySmoothTransform,
    (FT_Renderer_GetCBoxFunc)LegacySmoothGetCBox,
    (FT_Renderer_SetModeFunc)LegacySmoothSetMode,
    (FT_Raster_Funcs*)&legacy_ft_grays_guarded)

FT_DEFINE_RENDERER(ft_smooth_lcdv_renderer_class,
    FT_MODULE_RENDERER,
    sizeof(FT_RendererRec),
    "smooth-lcdv",
    0x10000L,
    0x20000L,
    0,
    (FT_Module_Constructor)LegacySmoothInit,
    (FT_Module_Destructor)LegacyRasterPoolDone,
    (FT_Module_Requester)0,
    FT_GLYPH_FORMAT_OUTLINE,
    (FT_Renderer_RenderFunc)LegacySmoothRenderLcdV,
    (FT_Renderer_TransformFunc)LegacySmoothTransform,
    (FT_Renderer_GetCBoxFunc)LegacySmoothGetCBox,
    (FT_Renderer_SetModeFunc)LegacySmoothSetMode,
    (FT_Raster_Funcs*)&legacy_ft_grays_guarded)

FT_DEFINE_RENDERER(ft_raster5_renderer_class,
    FT_MODULE_RENDERER,
    sizeof(FT_RendererRec),
    "raster5",
    0x10000L,
    0x20000L,
    0,
    (FT_Module_Constructor)LegacyRaster1Init,
    (FT_Module_Destructor)LegacyRasterPoolDone,
    (FT_Module_Requester)0,
    FT_GLYPH_FORMAT_OUTLINE,
    (FT_Renderer_RenderFunc)LegacyRaster5Render,
    (FT_Renderer_TransformFunc)LegacyRaster1Transform,
    (FT_Renderer_GetCBoxFunc)LegacyRaster1GetCBox,
    (FT_Renderer_SetModeFunc)LegacyRaster1SetMode,
    (FT_Raster_Funcs*)&legacy_ft_raster5_guarded)

}
