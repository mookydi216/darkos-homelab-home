#pragma once
#ifndef ES_APP_HOME_PAINT_H
#define ES_APP_HOME_PAINT_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

// Drawing for the home app. Every size is in units of a 640x480 screen; larger screens show the same, only sharper.
namespace Paint
{
	typedef unsigned int Color; // RRGGBBAA

	const Color INK = 0x0B0E13FF;
	const Color PANEL = 0x171C24FF;
	const Color FIELD = 0x2A303BFF;
	const Color WHITE = 0xFFFFFFFF;
	const Color SOFT = 0xD6DBE2FF;
	const Color MUTE = 0x9EA6B1FF;
	const Color FAINT = 0x5A6270FF;
	const Color BLUE = 0x1A9FFFFF;

	enum Align { FROM, MIDDLE, UNTIL }; // x is where the text starts, its middle, or its end

	float W();
	float H();
	float scale();
	Color fade(Color c, float alpha);

	void frame(); // once per picture on the screen
	void moving(); // something moves: draw the next pictures at full speed
	bool still();  // nothing has moved for a moment
	void forget(); // the screen goes away (a game starts): drop everything that lives in the graphics chip

	float width(const std::string& s, float px, bool bold = true);
	// y is the middle of the line. Returns the width that was drawn
	float text(float x, float y, const std::string& s, float px, Color c, bool bold = true, Align a = FROM, float maxWidth = 0);
	std::vector<std::string> wrap(const std::string& s, float px, float width, unsigned lines, bool bold = false);

	void rect(float x, float y, float w, float h, Color c);
	void gradient(float x, float y, float w, float h, Color top, Color bottom);
	void round(float x, float y, float w, float h, float r, Color c);
	void shadow(float x, float y, float w, float h, float r, float blur, float strength);
	void clip(float x, float y, float w, float h);
	void unclip();

	void star(float x, float y, float r, Color c);
	void triangle(float x, float y, float size, Color c); // "play"
	void wifi(float x, float y, Color c, int bars);
	void battery(float x, float y, int percent, bool charging);
	void spinner(float x, float y, float r);
	void ring(float x, float y, float size, int percent, Color c); // a circle that fills up; below 0: only the track
	void dice(float x, float y, float size, Color c);
	void toggle(float x, float y, float on);
	float button(float x, float y, const std::string& key, const std::string& what); // returns the next x

	// --- pictures, made by two helpers in the background ---
	struct Pixels
	{
		int w = 0, h = 0;
		std::vector<unsigned char> px; // RGBA, top line first
		bool plain = false;            // no cover was found: the name has to be written on it
		explicit operator bool() const { return w > 0 && h > 0; }
		unsigned char* at(int x, int y) { return &px[(size_t)(y * w + x) * 4]; }
		const unsigned char* at(int x, int y) const { return &px[(size_t)(y * w + x) * 4]; }
	};

	struct Picture
	{
		unsigned int tex = 0;
		int w = 0, h = 0;
		bool ready = false, plain = false;
		float shown = 0; // 0..1, fades in
		unsigned used = 0;
	};

	typedef std::function<Pixels()> Make;
	// The picture with this name, or nullptr while it is still being made. "plan" is asked once, here, and gives back the
	// slow part, which runs in the background and must not touch the lists of games
	Picture* picture(const std::string& name, const std::function<Make()>& plan);
	void drop(const std::string& startsWith);
	void draw(Picture* p, float x, float y, float w, float h, float alpha = 1, float dark = 0);
	void stop();

	Pixels load(const std::string& path);
	// the part x,y,w,h of a picture, resized
	Pixels part(const Pixels& p, float x, float y, float w, float h, int toW, int toH);
	Pixels fill(const Pixels& p, int toW, int toH); // cuts what does not fit
	Pixels trimmed(const Pixels& p);                // without see-through or black edges
	void corners(Pixels& p, float r);
	void over(Pixels& p, const Pixels& top, int x, int y, float alpha = 1);
	void darken(Pixels& p, float how);
	void blur(Pixels& p, int r);
}

#endif
