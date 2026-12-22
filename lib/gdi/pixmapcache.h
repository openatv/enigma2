#ifndef __pixmapcache_h
#define __pixmapcache_h

#include <lib/gdi/gpixmap.h>
#include <string>

void clearPixmapCache();

#ifndef SWIG

class PixmapCache
{
private:
	static uint MaximumSize;
public:
	static void PixmapDisposed(gPixmap *pixmap);
	// variant tells apart pixmaps rendered from one file, such as an SVG at several sizes
	static gPixmap* Get(const char *filename, const std::string &variant = std::string());
	static void Set(const char *filename, gPixmap *pixmap, const std::string &variant = std::string());
};

#endif

#endif
