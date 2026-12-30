// Lays out text with the real eTextPara code and prints where every character ends up.
// Usage: textlayout FONT < cases
// Case: x|width|left,right,center,block or bidi|wrap 0/1|marked position or -1|text with \t and \n escaped
// Output: one JSON list per case, [left, right, top] per character or null if nothing is drawn for it.

#include <lib/gdi/font.h>
#include <lib/gdi/gfont.h>
#include <lib/gdi/gpixmap.h>
#include <lib/gdi/region.h>
#include <lib/base/init.h>

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <sstream>

// Only layout is tested: replace what font.cpp needs for drawing and startup.
int debugLvl = 0;
void eDebugImpl(int, const char *, ...) {}
eAutoInit::~eAutoInit() {}
void eInit::add(int, eAutoInit *) {}
void eInit::remove(int, eAutoInit *) {}
fbClass *fbClass::getInstance() { return nullptr; }
gLookup::gLookup() : size(0), lookup(0) {}
void gLookup::build(int, const gPalette &, const gRGB &, const gRGB &) {}
gRegion::gRegion(const eRect &) {}
gRegion::~gRegion() {}
gRegion gRegion::operator&(const gRegion &) const { return *this; }
gRegion &gRegion::operator&=(const gRegion &) { return *this; }
DEFINE_REF(gFont);

static std::string unescape(const std::string &text)
{
	std::string result;
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == 't' || text[i + 1] == 'n'))
			result += text[++i] == 't' ? '\t' : '\n';
		else
			result += text[i];
	}
	return result;
}

int main(int argc, char **argv)
{
	static const std::map<std::string, int> directions = {{"left", eTextPara::dirLeft}, {"right", eTextPara::dirRight},
		{"center", eTextPara::dirCenter}, {"block", eTextPara::dirBlock}, {"bidi", eTextPara::dirBidi}};
	if (argc != 2)
		return 2;
	auto *renderer = new fontRenderClass();
	renderer->AddFont(argv[1], "Regular", 100);
	ePtr<gFont> font = new gFont("Regular", 24);

	std::string line;
	while (std::getline(std::cin, line))
	{
		std::istringstream fields(line);
		std::string x, width, direction, wrap, marked, text;
		std::getline(fields, x, '|');
		std::getline(fields, width, '|');
		std::getline(fields, direction, '|');
		std::getline(fields, wrap, '|');
		std::getline(fields, marked, '|');
		std::getline(fields, text);
		text = unescape(text);

		const int mark = atoi(marked.c_str());
		ePtr<eTextPara> para = new eTextPara(eRect(atoi(x.c_str()), 0, atoi(width.c_str()), 1000));
		para->setFont(font);
		if (para->renderString(text.c_str(), wrap == "1" ? RS_WRAP : 0, 0, mark))
			return 1;
		para->realign(directions.at(direction), mark, 0);

		int characters = 0;
		for (unsigned char c : text)
			characters += (c & 0xC0) != 0x80;
		printf("[");
		for (int i = 0; i < characters; ++i)
		{
			eRect box;
			if (para->getCharacterBBox(i, box))
				printf("%s[%d, %d, %d]", i ? ", " : "", box.left(), box.right(), box.top());
			else
				printf("%snull", i ? ", " : "");
		}
		printf("]\n");
	}
	return 0;
}
