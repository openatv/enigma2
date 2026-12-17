#ifndef __FONT_H
#define __FONT_H

#ifndef SWIG

#include <array>
#include <atomic>
#include <cstdint>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_CACHE_H
#include FT_CACHE_IMAGE_H
#include FT_CACHE_SMALL_BITMAPS_H
#include FT_STROKER_H
typedef FTC_ImageCache FTC_Image_Cache;
typedef FTC_ImageTypeRec FTC_Image_Desc;
typedef FTC_SBitCache FTC_SBit_Cache;
#include <vector>

#include <lib/gdi/fb.h>
#include <lib/gdi/esize.h>
#include <lib/gdi/epoint.h>
#include <lib/gdi/erect.h>
#include <string>
#include <string_view>
#include <lib/base/object.h>

#include <set>
#include <unordered_map>

class FontRenderClass;
class Font;
class gDC;
class gFont;
struct gRGB;
struct hb_font_t;

#endif
class fontRenderClass
{
#ifndef SWIG
	friend class Font;
	friend class eTextPara;
	fbClass *fb = nullptr;
	enum class FontRole { Primary, Replacement, Fallback };
	struct CachedFont
	{
		ePtr<Font> font;
		FontRole role = FontRole::Primary;
	};
	struct fontListEntry
	{
		std::string filename, face;
		int scale; // 100 is 1:1
		int renderflags;
		// Unique per registration, never reused: identifies its glyph bitmaps.
		uint32_t serial = 0;
		hb_font_t *shapingFont = nullptr;
		// Font wrappers created from this registration, cached ones included.
		// A replaced registration stays alive, retired, until this drops to 0.
		std::atomic<int> wrappers{0};
		// Limit retained wrappers and discard them with this registration.
		std::array<CachedFont, 8> fonts;
		size_t nextFont = 0;
		~fontListEntry();
	};

	FT_Library library;
	FTC_Manager cacheManager;	// the cache manager
	FTC_Image_Cache imageCache; // the glyph image cache
	FTC_SBit_Cache sbitsCache;	// the glyph small bitmaps cache
	FT_Stroker stroker;
	int strokerRadius;

	void retireLocked(fontListEntry *entry);
	void releaseRetiredLocked();
	int getFontLocked(ePtr<Font> &result, std::string_view face, int size, int tabwidth, int pointWidth, FontRole role);
	FT_Error getGlyphBitmap(FTC_Image_Desc *font, FT_UInt glyph_index, FTC_SBit *sbit);
	FT_Error getGlyphImage(FTC_Image_Desc *font, FT_UInt glyph_index, FT_Glyph *glyph, FT_Glyph *borderglyph, int bordersize);
	static fontRenderClass *instance;
	/* Transparent hasher + equality allow lookup by std::string_view
	 * without constructing a temporary std::string (C++17). */
	struct StringHash
	{
		using is_transparent = void;
		size_t operator()(std::string_view sv) const noexcept
		{ return std::hash<std::string_view>{}(sv); }
	};
	std::unordered_map<std::string, fontListEntry*, StringHash, std::equal_to<>> fontMap;
	// Replaced or cleared registrations that wrappers still use.
	std::vector<fontListEntry*> retiredFonts;
	std::vector<std::string> fontFacesCache;
	bool fontFacesCacheValid  = false;

	FTC_CMapCache cmapCache;
	inline FT_UInt getCharIndex(Font *font, unsigned long chr, int rflags);
#else
	fontRenderClass();
	~fontRenderClass();
#endif
public:
	float getLineHeight(const gFont &font);
	static fontRenderClass *getInstance();
#ifndef SWIG
	std::string AddFont(const std::string &filename, const std::string &name, int scale, int renderflags = 0);
	void ClearFonts();
	FT_Error FTC_Face_Requester(FTC_FaceID face_id, FT_Face *aface);
	int getFont(ePtr<Font> &result, std::string_view face, int size, int tabwidth = -1, int pointWidth = 0);
	std::vector<std::string> getFontFaces();
	fontRenderClass();
	~fontRenderClass();
#endif
};

#ifndef SWIG

#define RS_WRAP 1
#define RS_DOT 2
#define RS_DIRECT 4
#define RS_FADE 8

#define GS_ISSPACE 1
#define GS_ISFIRST 2
#define GS_USED 4
#define GS_INVERT 8
#define GS_SOFTHYPHEN 16
#define GS_HYPHEN 32
#define GS_COLORCHANGE 64
#define GS_LF 128
#define GS_FIXED 256
#define GS_MAYBREAK 512
#define GS_COLORRESET 1024
#define GS_RTL 2048
#define GS_POSITIONED 4096
#define GS_CANBREAK (GS_ISSPACE | GS_SOFTHYPHEN | GS_HYPHEN)

struct PositionedGlyph;

struct TextCluster
{
	int start, end;
	bool rtl;
};

struct pGlyph
{
	int x, y, w;
	unsigned long newcolor;
	ePtr<Font> font;
	FT_UInt glyph_index;
	int flags;
	eRect bbox;
	FT_Glyph image, borderimage;
	// Border width in pixels the images were made for; 0 uses the bitmap cache.
	int border = 0;
	// The images belong to the glyph's Font wrapper, not to this glyph.
	bool sharedImages = false;
	pGlyph()
	{
		image = NULL;
		borderimage = NULL;
	}
};

typedef std::vector<pGlyph> glyphString;

class Font;
class eLCD;

class eTextPara : public iObject
{
	DECLARE_REF(eTextPara);
	ePtr<Font> current_font, replacement_font, fallback_font;
	FT_Face current_face, replacement_face, fallback_face;
	static std::string replacement_facename;
	static std::string fallback_facename;
	static std::set<int> forced_replaces;

	eRect area;
	ePoint cursor;
	eSize maximum             = eSize(0, 0);
	int left;
	glyphString glyphs;
	// Allocated for shaping/bidi or when character and glyph indices diverge.
	std::vector<TextCluster> glyphClusters;
	int characterCount = 0;
	int lineCount             = 0;
	int totalheight           = 0;
	bool hasRtlParagraph = false;
	int bboxValid             = 0;
	eRect boundBox;
	int m_offset              = 0;
	bool m_blend              = false;
	int cachedLineHeight      = 0;
	int use_kerning           = 0;
	int previous              = 0;

	int appendGlyph(Font *current_font, FT_Face current_face, FT_UInt glyphIndex, int flags, int rflags, int border, bool last,
					bool activate_newcolor, unsigned long newcolor, const PositionedGlyph *position = nullptr);
	void newLine(int flags);
	// The caller holds ftlock.
	void setFont(Font *font, Font *replacement_font, Font *fallback_font);
	void calc_bbox();

public:
	eTextPara(eRect area, ePoint start = ePoint(-1, -1))
		: current_font(0), replacement_font(0), fallback_font(0),
		  current_face(0), replacement_face(0), fallback_face(0),
		  area(area), cursor(start), left(start.x())
	{
	}
	virtual ~eTextPara();

	static void setReplacementFont(std::string font) { replacement_facename = font; }
	static void forceReplacementGlyph(int unicode) { forced_replaces.insert(unicode); }
	static void clearForcedReplacementGlyphs() { forced_replaces.clear(); }

	static void setFallbackFont(std::string font) { fallback_facename = font; }

	void setFont(const gFont *font, int tabwidth = -1);
	int renderString(const char *string, int flags = 0, int border = 0, int markedpos = -1);

	void clear();
	int getLineCount(void) const { return lineCount; }

	void setBlend(bool blend) { m_blend = blend; }

	void blit(gDC &dc, const ePoint &offset, const gRGB &background, const gRGB &foreground, bool border = false, bool marked = false);

	enum
	{
		dirLeft,
		dirRight,
		dirCenter,
		dirBlock,
		dirCenterIfFits,
		dirBidi
	};

	void setTextOffset(int offset)
	{
		m_offset = offset;
	}
	void realign(int dir, int markedpos = -1, int scrollpos = 0);
	int getTextOffset()
	{
		return m_offset;
	}

	const eRect &getBoundBox()
	{
		if (!bboxValid)
			calc_bbox();

		return boundBox;
	}

	const int size() const
	{
		return glyphs.size();
	}

	const eRect &getGlyphBBox(int num) const
	{
		ASSERT(num >= 0);
		ASSERT(num < (int)glyphs.size());
		return glyphs[num].bbox;
	}

	int getCharacterCount() const { return characterCount; }
	// Some characters run left-to-right and some right-to-left.
	bool hasMixedDirections() const;
	// Width of the first k characters in logical order, k = 0..characterCount:
	// from their leftmost glyph edge to their furthest pen position.
	std::vector<int> prefixWidths() const;
	// Byte offset in string after each character renderString counts, after 0.
	static std::vector<size_t> characterBoundaries(const char *string);

	bool getCharacterBBox(int position, eRect &box) const;
	bool getCaretBBox(int position, eRect &box) const;
	std::vector<eRect> getSelectionBoxes(int position, int length) const;
	void setCharacterFlag(int position, int flag);

	void setGlyphFlag(int g, int f)
	{
		ASSERT(g >= 0);
		ASSERT(g < (int)glyphs.size());
		glyphs[g].flags |= f;
	}

	void clearGlyphFlag(int g, int f)
	{
		ASSERT(g >= 0);
		ASSERT(g < (int)glyphs.size());
		glyphs[g].flags &= ~f;
	}
};

class Font : public iObject
{
	DECLARE_REF(Font);

public:
	// The dimensions and render flags are fixed when the wrapper is created.
	FTC_ScalerRec scaler{};
	FTC_Image_Desc font{};
	fontRenderClass *renderer;
	// The registration behind scaler.face_id, kept alive while this wrapper exists.
	fontRenderClass::fontListEntry *const entry;
	hb_font_t *getShapingFont(FT_Face face);
	FT_UInt getCharIndex(unsigned int codepoint);
	int getGlyphAdvance(FT_Face face, FT_UInt glyphIndex);
	FT_Error getGlyphBitmap(FT_UInt glyph_index, FTC_SBit *sbit);
	FT_Error getGlyphImage(FT_UInt glyph_index, FT_Glyph *glyph, FT_Glyph *borderglyph, int bordersize);
	int tabwidth;
	// Rasterized fill and stroked border bitmaps of bordered glyphs, by
	// border width and glyph index. Only used under the font lock; freed with
	// the wrapper, which glyphs using them keep alive.
	struct BorderedGlyph
	{
		FT_Glyph fill, border;
		size_t bytes;
	};
	static constexpr size_t maxBorderedGlyphs = 512;
	// Bitmap bytes cached by all wrappers together. Freed without the font lock.
	static constexpr size_t maxBorderedGlyphBytes = 4 << 20;
	static inline std::atomic<size_t> borderedGlyphBytes{0};
	std::unordered_map<uint64_t, BorderedGlyph> borderedGlyphs;
	Font(fontRenderClass *render, fontRenderClass::fontListEntry *entry, int width, int height, int tabwidth);
	virtual ~Font();
};

extern fontRenderClass *font;

#endif // !SWIG

#endif
