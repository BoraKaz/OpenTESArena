#include <SDL3/SDL.h>

#include "Surface.h"
#include "../Math/Rect.h"

#include "components/debug/Debug.h"
#include "components/utilities/String.h"

Surface::Surface()
{
	this->surface = nullptr;
}

Surface::Surface(Surface &&surface)
{
	this->surface = surface.surface;
	surface.surface = nullptr;
}

Surface::~Surface()
{
	if (this->surface != nullptr)
	{
		SDL_DestroySurface(this->surface);
	}
}

void Surface::init(SDL_Surface *surface)
{
	DebugAssert(this->surface == nullptr);
	this->surface = surface;
}

Surface &Surface::operator=(Surface &&surface)
{
	if (this->surface != surface.surface)
	{
		if (this->surface != nullptr)
		{
			SDL_DestroySurface(this->surface);
		}

		this->surface = surface.surface;
	}
	
	surface.surface = nullptr;
	return *this;
}

Surface Surface::loadBMP(const char *filename, uint32_t format)
{
	if (String::isNullOrEmpty(filename))
	{
		return Surface();
	}

	SDL_Surface *surface = SDL_LoadBMP(filename);
	if (surface == nullptr)
	{
		DebugLogWarning("Could not load .BMP \"" + std::string(filename) + "\".");
		return Surface();
	}

	// Convert to the given pixel format.
	SDL_Surface *optimizedSurface = SDL_ConvertSurface(surface, static_cast<SDL_PixelFormat>(format));
	SDL_DestroySurface(surface);

	Surface newSurface;
	newSurface.init(optimizedSurface);
	return newSurface;
}

Surface Surface::createWithFormat(int width, int height, int depth, uint32_t format)
{
	static_cast<void>(depth);

	Surface surface;
	surface.init(SDL_CreateSurface(width, height, static_cast<SDL_PixelFormat>(format)));
	return surface;
}

Surface Surface::createWithFormatFrom(void *pixels, int width, int height, int depth, int pitch, uint32_t format)
{
	static_cast<void>(depth);

	Surface surface;
	surface.init(SDL_CreateSurfaceFrom(width, height, static_cast<SDL_PixelFormat>(format), pixels, pitch));
	return surface;
}

int Surface::getWidth() const
{
	return this->surface->w;
}

int Surface::getHeight() const
{
	return this->surface->h;
}

Span2D<uint32_t> Surface::getPixels()
{
	return Span2D<uint32_t>(reinterpret_cast<uint32_t*>(this->surface->pixels), this->surface->w, this->surface->h);
}

Span2D<const uint32_t> Surface::getPixels() const
{
	return Span2D<const uint32_t>(reinterpret_cast<const uint32_t*>(this->surface->pixels), this->surface->w, this->surface->h);
}

SDL_Surface *Surface::get() const
{
	return this->surface;
}

uint32_t Surface::mapRGB(uint8_t r, uint8_t g, uint8_t b) const
{
	const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(this->surface->format);
	return SDL_MapRGB(details, nullptr, r, g, b);
}

uint32_t Surface::mapRGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a) const
{
	const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(this->surface->format);
	return SDL_MapRGBA(details, nullptr, r, g, b, a);
}

void Surface::fill(uint32_t color)
{
	SDL_FillSurfaceRect(this->surface, nullptr, color);
}

void Surface::fill(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	this->fill(this->mapRGBA(r, g, b, a));
}

void Surface::fill(uint8_t r, uint8_t g, uint8_t b)
{
	this->fill(r, g, b, 255);
}

void Surface::fillRect(const Rect &rect, uint32_t color)
{
	const SDL_Rect rectSdl = rect.getSdlRect();
	SDL_FillSurfaceRect(this->surface, &rectSdl, color);
}

void Surface::fillRect(const Rect &rect, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	this->fillRect(rect, this->mapRGBA(r, g, b, a));
}

void Surface::fillRect(const Rect &rect, uint8_t r, uint8_t g, uint8_t b)
{
	this->fillRect(rect, r, g, b, 255);
}

void Surface::blit(Surface &dst, const Rect &dstRect) const
{
	SDL_Rect dstRectSdl = dstRect.getSdlRect();
	SDL_BlitSurface(this->surface, nullptr, dst.surface, &dstRectSdl);
}

void Surface::blit(Surface &dst, int dstX, int dstY) const
{
	const Rect dstRect(dstX, dstY, this->getWidth(), this->getHeight());
	this->blit(dst, dstRect);
}

void Surface::blitRect(const Rect &srcRect, Surface &dst, const Rect &dstRect) const
{
	const SDL_Rect srcRectSdl = srcRect.getSdlRect();
	SDL_Rect dstRectSdl = dstRect.getSdlRect();
	SDL_BlitSurface(this->surface, &srcRectSdl, dst.surface, &dstRectSdl);
}

void Surface::blitRect(const Rect &srcRect, Surface &dst, int dstX, int dstY) const
{
	const Rect dstRect(dstX, dstY, this->getWidth(), this->getHeight());
	this->blitRect(srcRect, dst, dstRect);
}

void Surface::clear()
{
	if (this->surface != nullptr)
	{
		SDL_DestroySurface(this->surface);
		this->surface = nullptr;
	}
}
