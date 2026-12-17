#include <SDL3/SDL.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_vulkan.h>

#include "ArenaRenderUtils.h"
#include "Window.h"
#include "../Math/Constants.h"
#include "../Math/MathUtils.h"
#include "../Math/Rect.h"
#include "../UI/Surface.h"
#include "../Utilities/Platform.h"

#include "components/debug/Debug.h"

namespace
{
	uint64_t GetSdlWindowFlags(RenderWindowMode windowMode, uint64_t additionalFlags)
	{
		uint64_t flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
		if (windowMode == RenderWindowMode::Window)
		{
			flags |= SDL_WINDOW_RESIZABLE;
		}
		else if ((windowMode == RenderWindowMode::BorderlessFullscreen) || (windowMode == RenderWindowMode::ExclusiveFullscreen))
		{
			flags |= SDL_WINDOW_FULLSCREEN;
		}

		flags |= additionalFlags;

		return flags;
	}

	const char *GetSdlWindowTitle()
	{
		return "OpenTESArena";
	}

	Int2 GetWindowDimsForMode(RenderWindowMode windowMode, int fallbackWidth, int fallbackHeight)
	{
		if (windowMode == RenderWindowMode::ExclusiveFullscreen)
		{
			// Use desktop resolution of the primary display device. In the future, the display device could be
			// an option in the options menu.
			const SDL_DisplayID displayID = SDL_GetPrimaryDisplay();
			const SDL_DisplayMode *displayMode = SDL_GetDesktopDisplayMode(displayID);
			if (displayMode != nullptr)
			{
				return Int2(displayMode->w, displayMode->h);
			}
			else
			{
				DebugLogErrorFormat("Couldn't get desktop display mode, using given window dimensions \"%dx%d\" (%s).", fallbackWidth, fallbackHeight, SDL_GetError());
			}
		}

		return Int2(fallbackWidth, fallbackHeight);
	}
}

Window::Window()
{
	this->window = nullptr;
	this->additionalFlags = 0;
	this->letterboxMode = 0;
	this->fullGameWindow = false;
}

Window::~Window()
{
	SDL_DestroyWindow(this->window);
	SDL_Quit();
}

bool Window::init(int width, int height, RenderWindowMode windowMode, uint64_t additionalFlags, int letterboxMode, bool fullGameWindow)
{
	DebugLog("Initializing.");

	if (!SDL_Init(SDL_INIT_VIDEO)) // Required for SDL_GetDesktopDisplayMode() to work for exclusive fullscreen.
	{
		DebugLogErrorFormat("Couldn't init SDL video subsystem (%s).", SDL_GetError());
		return false;
	}

	if ((width <= 0) || (height <= 0))
	{
		DebugLogErrorFormat("Invalid window dimensions %dx%d.", width, height);
		return false;
	}

	const char *windowTitle = GetSdlWindowTitle();
	const uint64_t windowFlags = GetSdlWindowFlags(windowMode, additionalFlags);
	const Int2 windowDims = GetWindowDimsForMode(windowMode, width, height);
	this->window = SDL_CreateWindow(windowTitle, windowDims.x, windowDims.y, windowFlags);
	if (this->window == nullptr)
	{
		DebugLogErrorFormat("Couldn't create SDL_Window (dimensions: %dx%d, window mode: %d, %s).", width, height, windowMode, SDL_GetError());
		return false;
	}

	if (windowMode == RenderWindowMode::Window)
	{
		SDL_SetWindowPosition(this->window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	}
	else if (windowMode == RenderWindowMode::ExclusiveFullscreen)
	{
		const SDL_DisplayMode *desktopMode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
		if (desktopMode != nullptr)
		{
			SDL_SetWindowFullscreenMode(this->window, desktopMode);
		}
	}

	this->additionalFlags = additionalFlags;

	// Initialize display modes list for the current window.
	// @todo: these display modes will only work on the display device the window was initialized on
	const SDL_DisplayID displayID = SDL_GetDisplayForWindow(this->window);
	int displayModeCount = 0;
	SDL_DisplayMode **displayModes = SDL_GetFullscreenDisplayModes(displayID, &displayModeCount);
	if (displayModes != nullptr)
	{
		for (int i = 0; i < displayModeCount; i++)
		{
			const SDL_DisplayMode *mode = displayModes[i];
			const SDL_PixelFormatDetails *formatDetails = SDL_GetPixelFormatDetails(mode->format);
			// Skip indexed and low-color modes. Desktop modes are commonly 32-bit packed 24-bit color.
			if ((formatDetails != nullptr) && (formatDetails->bits_per_pixel >= 24))
			{
				const int refreshRate = static_cast<int>(mode->refresh_rate + 0.5f);
				this->displayModes.emplace_back(RenderDisplayMode(mode->w, mode->h, refreshRate));
			}
		}

		SDL_free(displayModes);
	}

	this->letterboxMode = letterboxMode;
	this->fullGameWindow = fullGameWindow;

	return true;
}

Int2 Window::getLogicalDimensions() const
{
	int logicalWidth, logicalHeight;
	SDL_GetWindowSize(this->window, &logicalWidth, &logicalHeight);
	return Int2(logicalWidth, logicalHeight);
}

Int2 Window::getPixelDimensions() const
{
	int pixelWidth, pixelHeight;
	if (!SDL_GetWindowSizeInPixels(this->window, &pixelWidth, &pixelHeight))
	{
		DebugLogErrorFormat("Couldn't get window pixel dimensions (%s).", SDL_GetError());
		return Int2();
	}

	return Int2(pixelWidth, pixelHeight);
}

double Window::getLogicalToPixelScale() const
{
	const Int2 logicalDims = this->getLogicalDimensions();
	const Int2 pixelDims = this->getPixelDimensions();
	return static_cast<double>(pixelDims.x) / static_cast<double>(logicalDims.x);
}

double Window::getAspectRatio() const
{
	const Int2 dims = this->getPixelDimensions();
	return static_cast<double>(dims.x) / static_cast<double>(dims.y);
}

double Window::getLetterboxAspectRatio() const
{
	if (this->letterboxMode == 0)
	{
		return 16.0 / 10.0;
	}
	else if (this->letterboxMode == 1)
	{
		return 4.0 / 3.0;
	}
	else if (this->letterboxMode == 2)
	{
		// Stretch to fill.
		const Int2 windowDims = this->getPixelDimensions();
		return static_cast<double>(windowDims.x) / static_cast<double>(windowDims.y);
	}
	else
	{
		DebugUnhandledReturnMsg(double, std::to_string(this->letterboxMode));
	}
}

Int2 Window::getSceneViewDimensions() const
{
	constexpr double classicViewHeightRatio = static_cast<double>(ArenaRenderUtils::SCENE_VIEW_HEIGHT) / ArenaRenderUtils::SCREEN_HEIGHT_REAL;

	const Int2 windowDims = this->getPixelDimensions();
	const int viewHeight = this->fullGameWindow ? windowDims.y : MathUtils::ceilToInt(windowDims.y * classicViewHeightRatio);

	return Int2(windowDims.x, viewHeight);
}

double Window::getSceneViewAspectRatio() const
{
	const Int2 viewDims = this->getSceneViewDimensions();
	return static_cast<double>(viewDims.x) / static_cast<double>(viewDims.y);
}

Rect Window::getLetterboxRect() const
{
	const Int2 windowDims = this->getPixelDimensions();
	const double windowAspect = static_cast<double>(windowDims.x) / static_cast<double>(windowDims.y);
	const double letterboxAspect = this->getLetterboxAspectRatio();

	Rect rect;

	// Compare the two aspects to decide what the letterbox dimensions are.
	if (std::abs(windowAspect - letterboxAspect) < Constants::Epsilon)
	{
		// Equal aspects. The letterbox is equal to the screen size.
		rect.x = 0;
		rect.y = 0;
		rect.width = windowDims.x;
		rect.height = windowDims.y;
	}
	else if (windowAspect > letterboxAspect)
	{
		// Native window is wider = empty left and right.
		const int subWidth = MathUtils::ceilToInt(static_cast<double>(windowDims.y) * letterboxAspect);
		rect.x = (windowDims.x - subWidth) / 2;
		rect.y = 0;
		rect.width = subWidth;
		rect.height = windowDims.y;
	}
	else
	{
		// Native window is taller = empty top and bottom.
		const int subHeight = MathUtils::ceilToInt(static_cast<double>(windowDims.x) / letterboxAspect);
		rect.x = 0;
		rect.y = (windowDims.y - subHeight) / 2;
		rect.width = windowDims.x;
		rect.height = subHeight;
	}

	return rect;
}

Int2 Window::nativeToOriginal(Int2 nativePoint) const
{
	const Rect letterboxRect = this->getLetterboxRect();
	const Int2 letterboxPoint(
		nativePoint.x - letterboxRect.x,
		nativePoint.y - letterboxRect.y);

	// Then from letterbox point to original point.
	const double letterboxXPercent = static_cast<double>(letterboxPoint.x) / static_cast<double>(letterboxRect.width);
	const double letterboxYPercent = static_cast<double>(letterboxPoint.y) / static_cast<double>(letterboxRect.height);

	const double originalWidthReal = ArenaRenderUtils::SCREEN_WIDTH_REAL;
	const double originalHeightReal = ArenaRenderUtils::SCREEN_HEIGHT_REAL;

	const Int2 originalPoint(
		static_cast<int>(originalWidthReal * letterboxXPercent),
		static_cast<int>(originalHeightReal * letterboxYPercent));

	return originalPoint;
}

Rect Window::nativeToOriginal(const Rect &nativeRect) const
{
	const Int2 newTopLeft = this->nativeToOriginal(nativeRect.getTopLeft());
	const Int2 newBottomRight = this->nativeToOriginal(nativeRect.getBottomRight());
	return Rect(
		newTopLeft.x,
		newTopLeft.y,
		newBottomRight.x - newTopLeft.x,
		newBottomRight.y - newTopLeft.y);
}

Int2 Window::originalToNative(Int2 originalPoint) const
{
	// From original point to letterbox point.
	const double originalXPercent = static_cast<double>(originalPoint.x) / ArenaRenderUtils::SCREEN_WIDTH_REAL;
	const double originalYPercent = static_cast<double>(originalPoint.y) / ArenaRenderUtils::SCREEN_HEIGHT_REAL;

	const Rect letterbox = this->getLetterboxRect();
	const double letterboxWidthReal = static_cast<double>(letterbox.width);
	const double letterboxHeightReal = static_cast<double>(letterbox.height);

	// Convert to letterbox point. Round to avoid off-by-one errors.
	const Int2 letterboxPoint(
		MathUtils::roundToInt(letterboxWidthReal * originalXPercent),
		MathUtils::roundToInt(letterboxHeightReal * originalYPercent));

	// Then from letterbox point to native point.
	const Int2 nativePoint(
		letterboxPoint.x + letterbox.x,
		letterboxPoint.y + letterbox.y);

	return nativePoint;
}

Rect Window::originalToNative(const Rect &originalRect) const
{
	const Int2 newTopLeft = this->originalToNative(originalRect.getTopLeft());
	const Int2 newBottomRight = this->originalToNative(originalRect.getBottomRight());
	return Rect(
		newTopLeft.x,
		newTopLeft.y,
		newBottomRight.x - newTopLeft.x,
		newBottomRight.y - newTopLeft.y);
}

bool Window::letterboxContains(Int2 nativePoint) const
{
	const Rect letterboxRect = this->getLetterboxRect();
	return letterboxRect.contains(nativePoint);
}

void Window::setMode(RenderWindowMode mode)
{
	if (mode == RenderWindowMode::ExclusiveFullscreen)
	{
		const SDL_DisplayMode *displayMode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
		if (displayMode == nullptr)
		{
			DebugLogErrorFormat("Couldn't get desktop display mode for exclusive fullscreen (%s).", SDL_GetError());
			return;
		}

		if (!SDL_SetWindowFullscreenMode(this->window, displayMode))
		{
			DebugLogErrorFormat("Couldn't set window display mode to %dx%d %dHz for exclusive fullscreen (%s).", displayMode->w, displayMode->h, static_cast<int>(displayMode->refresh_rate + 0.5f), SDL_GetError());
			return;
		}
	}
	else if (!SDL_SetWindowFullscreenMode(this->window, nullptr))
	{
		DebugLogErrorFormat("Couldn't clear exclusive fullscreen mode (%s).", SDL_GetError());
		return;
	}

	const bool fullscreen = mode != RenderWindowMode::Window;
	if (!SDL_SetWindowFullscreen(this->window, fullscreen))
	{
		DebugLogErrorFormat("Couldn't set window fullscreen to %d (%s).", fullscreen ? 1 : 0, SDL_GetError());
		return;
	}
}

void Window::setIcon(const Surface &icon)
{
	SDL_SetWindowIcon(this->window, icon.get());
}

void Window::setTitle(const char *title)
{
	SDL_SetWindowTitle(this->window, title);
}

void Window::warpMouse(int logicalX, int logicalY)
{
	SDL_WarpMouseInWindow(this->window, static_cast<float>(logicalX), static_cast<float>(logicalY));
}
