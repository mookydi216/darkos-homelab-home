#include "home/Paint.h"
#include "utils/FileSystemUtil.h"

#include "Log.h"
#include "math/Transform4x4f.h"
#include "math/Vector2i.h"
#include "renderers/Renderer.h"
#include "resources/Font.h"
#include "ImageIO.h"

#include <SDL_timer.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>

namespace Paint
{
	using Renderer::Vertex;

	static float S = 1, sw = 640, sh = 480;
	static float top = 0; // the quick panel's bar with the frames and the battery: everything starts below it
	static unsigned frames = 0, lastTick = 0;
	static float step = 0.016f; // seconds since the last frame

	float W() { return sw; }
	float H() { return sh; }
	float scale() { return S; }

	static unsigned lastMove = 0;
	void moving() { lastMove = SDL_GetTicks(); }
	bool still() { return SDL_GetTicks() - lastMove > 400; }

	Color fade(Color c, float alpha)
	{
		alpha = std::max(0.f, std::min(1.f, alpha));
		return (c & 0xFFFFFF00) | (Color)((c & 0xFF) * alpha + .5f);
	}

	static Transform4x4f shifted(const Vector3f& by)
	{
		Transform4x4f t = Transform4x4f::Identity();
		t.translate(by);
		return t;
	}

	static void quads(const std::vector<Vertex>& v, unsigned int tex)
	{
		if (v.empty())
			return;
		Renderer::setMatrix(shifted(Vector3f(0, std::floor(top * S + .5f), 0)));
		Renderer::bindTexture(tex);
		Renderer::drawTriangleStrips(v.data(), (unsigned)v.size());
		Renderer::bindTexture(0);
	}

	// adds one rectangle to a strip; the repeated corners join it to the one before
	static void quad(std::vector<Vertex>& v, float x, float y, float x2, float y2, float u, float t, float u2, float t2, Color top, Color bottom)
	{
		Vertex a(Vector2f(x, y), Vector2f(u, t), top), b(Vector2f(x, y2), Vector2f(u, t2), bottom);
		Vertex c(Vector2f(x2, y), Vector2f(u2, t), top), d(Vector2f(x2, y2), Vector2f(u2, t2), bottom);
		if (!v.empty())
		{
			v.push_back(v.back());
			v.push_back(a);
		}
		v.push_back(a); v.push_back(b); v.push_back(c); v.push_back(d);
	}

	// --- text -------------------------------------------------------------------------------------------------------

	struct Line { std::shared_ptr<Font> font; std::unique_ptr<TextCache> cache; unsigned used; };
	static std::map<std::pair<int, bool>, std::shared_ptr<Font>> fonts;
	static std::unordered_map<std::string, Line> lines;

	static std::shared_ptr<Font> font(float px, bool bold)
	{
		auto key = std::make_pair(std::max(6, (int)(px * S + .5f)), bold);
		auto& f = fonts[key];
		if (!f)
			f = Font::get(key.first, bold ? ":/Roboto-Bold.ttf" : ":/Roboto-Medium.ttf");
		return f;
	}

	float width(const std::string& s, float px, bool bold)
	{
		return font(px, bold)->sizeText(s).x() / S;
	}

	static size_t before(const std::string& s, size_t at) // the start of the letter in front of "at" (UTF-8)
	{
		while (at > 0 && ((unsigned char)s[--at] & 0xC0) == 0x80) {}
		return at;
	}

	float text(float x, float y, const std::string& s, float px, Color c, bool bold, Align a, float maxWidth)
	{
		if (s.empty() || !(c & 0xFF))
			return 0;
		std::string key = std::to_string((int)(px * 10)) + (bold ? "b" : "m") + std::to_string((int)maxWidth) + "\t" + s;
		auto it = lines.find(key);
		if (it == lines.end())
		{
			auto f = font(px, bold);
			std::string t = s;
			if (maxWidth > 0 && f->sizeText(t).x() > maxWidth * S)
			{
				size_t n = t.size();
				while (n > 0 && f->sizeText(t.substr(0, n) + "…").x() > maxWidth * S)
					n = before(t, n);
				while (n > 0 && t[n - 1] == ' ')
					n--;
				t = t.substr(0, n) + "…";
			}
			Line l;
			l.font = f;
			l.cache.reset(f->buildTextCache(t, 0, 0, 0xFFFFFFFF));
			it = lines.insert(std::make_pair(key, std::move(l))).first;
		}
		Line& l = it->second;
		l.used = frames;
		float w = l.cache->metrics.size.x();
		float left = x * S - (a == FROM ? 0 : a == MIDDLE ? w / 2 : w);
		l.cache->setColor(c);
		Renderer::setMatrix(shifted(Vector3f(std::floor(left + .5f), std::floor(top * S + .5f) + std::floor(y * S - l.font->getHeight() / 2 + .5f), 0)));
		l.font->renderTextCache(l.cache.get());
		return w / S;
	}

	std::vector<std::string> wrap(const std::string& s, float px, float width_, unsigned max, bool bold)
	{
		auto f = font(px, bold);
		std::vector<std::string> out;
		std::string line, word;
		auto flush = [&] { if (out.size() < max) out.push_back(line); line.clear(); };
		for (size_t i = 0; i <= s.size() && out.size() < max; i++)
		{
			char c = i < s.size() ? s[i] : '\n';
			if (c != ' ' && c != '\n' && c != '\r' && c != '\t') { word += c; continue; }
			if (!word.empty())
			{
				if (!line.empty() && f->sizeText(line + " " + word).x() > width_ * S)
					flush();
				line += (line.empty() ? "" : " ") + word;
				word.clear();
			}
			if (c == '\n' && !line.empty())
				flush();
		}
		if (out.size() == max && max > 0 && !line.empty())
			out.back() += "…";
		return out;
	}

	// --- shapes: rounded rectangles come from small pictures of one, so that their edges are smooth ----------------------

	struct Mask { unsigned int tex; int size; int edge; };
	static std::map<std::pair<int, int>, Mask> masks; // corner, blur

	static const Mask& mask(int r, int soft)
	{
		auto key = std::make_pair(r, soft);
		auto it = masks.find(key);
		if (it != masks.end())
			return it->second;
		int e = r + soft, n = e * 2 + 2; // e = what one corner needs
		std::vector<unsigned char> p((size_t)(n * n) * 4, 255);
		for (int y = 0; y < n; y++)
			for (int x = 0; x < n; x++)
			{
				float half = n / 2.f - soft, dx = std::max(0.f, std::fabs(x + .5f - n / 2.f) - (half - r)), dy = std::max(0.f, std::fabs(y + .5f - n / 2.f) - (half - r));
				float d = std::sqrt(dx * dx + dy * dy) - r, a; // how far outside the shape
				if (soft)
				{
					a = std::max(0.f, std::min(1.f, .5f - d / (2.f * soft)));
					a = a * a * (3 - 2 * a);
				}
				else
					a = std::max(0.f, std::min(1.f, .5f - d));
				p[(size_t)(y * n + x) * 4 + 3] = (unsigned char)(a * 255 + .5f);
			}
		Mask m;
		m.tex = Renderer::createTexture(Renderer::Texture::RGBA, true, false, n, n, p.data());
		m.size = n;
		m.edge = e;
		return masks[key] = m;
	}

	static void nine(float x, float y, float w, float h, const Mask& m, float edge, Color c)
	{
		c = Renderer::convertColor(c);
		float ex = std::min(edge, w / 2), ey = std::min(edge, h / 2), t = (float)m.edge / m.size;
		float xs[4] = { x, x + ex, x + w - ex, x + w }, ys[4] = { y, y + ey, y + h - ey, y + h }, us[4] = { 0, t, 1 - t, 1 };
		std::vector<Vertex> v;
		v.reserve(54);
		for (int j = 0; j < 3; j++)
			for (int i = 0; i < 3; i++)
				if (xs[i + 1] > xs[i] && ys[j + 1] > ys[j])
					quad(v, xs[i], ys[j], xs[i + 1], ys[j + 1], us[i], us[j], us[i + 1], us[j + 1], c, c);
		quads(v, m.tex);
	}

	void rect(float x, float y, float w, float h, Color c) { gradient(x, y, w, h, c, c); }

	void gradient(float x, float y, float w, float h, Color top, Color bottom)
	{
		std::vector<Vertex> v;
		quad(v, x * S, y * S, (x + w) * S, (y + h) * S, 0, 0, 0, 0, Renderer::convertColor(top), Renderer::convertColor(bottom));
		quads(v, 0);
	}

	void round(float x, float y, float w, float h, float r, Color c)
	{
		if (!(c & 0xFF) || w <= 0 || h <= 0)
			return;
		r = std::min(r, std::min(w, h) / 2);
		int px = std::max(1, (int)(r * S + .5f));
		nine(std::floor(x * S + .5f), std::floor(y * S + .5f), std::floor(w * S + .5f), std::floor(h * S + .5f), mask(px, 0), (float)px, c);
	}

	void shadow(float x, float y, float w, float h, float r, float blur_, float strength)
	{
		int soft = std::max(2, (int)(blur_ * S)), px = std::max(1, (int)(r * S));
		nine(x * S - soft, y * S - soft, w * S + soft * 2, h * S + soft * 2, mask(px, soft), (float)(px + soft), fade(0x000000FF, strength));
	}

	void clip(float x, float y, float w, float h) { Renderer::pushClipRect(Vector2i((int)(x * S), (int)((y + top) * S)), Vector2i(std::max(1, (int)(w * S)), std::max(1, (int)(h * S)))); }
	void unclip() { Renderer::popClipRect(); }

	// smooth symbols: worked out once, four times finer than the screen
	static unsigned int symbol(const std::string& name, int px, const std::function<bool(float, float)>& inside)
	{
		static std::map<std::string, unsigned int>* all = nullptr;
		if (!all)
			all = new std::map<std::string, unsigned int>();
		if (name.empty()) { all->clear(); return 0; }
		auto key = name + std::to_string(px);
		auto it = all->find(key);
		if (it != all->end())
			return it->second;
		std::vector<unsigned char> p((size_t)(px * px) * 4, 255);
		for (int y = 0; y < px; y++)
			for (int x = 0; x < px; x++)
			{
				int n = 0;
				for (int k = 0; k < 16; k++)
					n += inside((x + (k % 4 + .5f) / 4) / px, (y + (k / 4 + .5f) / 4) / px);
				p[(size_t)(y * px + x) * 4 + 3] = (unsigned char)(n * 255 / 16);
			}
		return (*all)[key] = Renderer::createTexture(Renderer::Texture::RGBA, true, false, px, px, p.data());
	}

	static void stamp(const std::string& name, float cx, float cy, float size, Color c, const std::function<bool(float, float)>& inside)
	{
		int px = std::max(4, (int)(size * S + .5f));
		unsigned int tex = symbol(name, px, inside);
		float x = std::floor(cx * S - px / 2.f + .5f), y = std::floor(cy * S - px / 2.f + .5f);
		std::vector<Vertex> v;
		c = Renderer::convertColor(c);
		quad(v, x, y, x + px, y + px, 0, 0, 1, 1, c, c);
		quads(v, tex);
	}

	void star(float x, float y, float r, Color c)
	{
		stamp("star", x, y, r * 2, c, [](float u, float v) {
			float a = std::atan2(u - .5f, .53f - v), d = std::hypot(u - .5f, v - .53f) * 2;
			float seg = (float)M_PI / 5, k = std::fabs(std::fmod(a + (float)M_PI * 2 + seg, seg * 2) - seg); // angle from the nearest point
			float R = 1.f, i = .45f; // from a point (R at 0) to a dent (i at seg)
			float px = R, py = 0, qx = i * std::cos(seg), qy = i * std::sin(seg), dx = std::cos(k), dy = std::sin(k);
			float t = (px * (qy - py) - py * (qx - px)) / (dx * (qy - py) - dy * (qx - px));
			return d < t;
		});
	}

	void triangle(float x, float y, float size, Color c)
	{
		stamp("play", x + size / 2, y, size, c, [](float u, float v) { return u > .08f && u < .94f && std::fabs(v - .5f) < (.94f - u) * .56f; });
	}

	void wifi(float x, float y, Color c, int bars)
	{
		for (int i = 0; i < 3; i++)
			stamp("wifi" + std::to_string(i), x, y, 18, fade(c, i < bars ? 1 : .3f), [i](float u, float v) {
				float dx = u - .5f, dy = .86f - v, d = std::hypot(dx, dy), r = .09f + .27f * i;
				if (i == 0) return d < .1f;
				return dy > std::fabs(dx) * .92f && d > r && d < r + .125f;
			});
	}

	void battery(float x, float y, int percent, bool charging)
	{
		Color c = charging ? 0x6FD06BFF : percent <= 15 ? 0xF0605AFF : WHITE;
		stamp("batt", x + 11, y, 24, WHITE, [](float u, float v) {
			float X = u * 24, Y = v * 24 - 6.5f;
			bool out = X >= 0 && X <= 20 && Y >= 0 && Y <= 11, in = X >= 1.4f && X <= 18.6f && Y >= 1.4f && Y <= 9.6f;
			return (out && !in) || (X > 21 && X < 22.6f && Y > 3.4f && Y < 7.6f);
		});
		rect(x + 1.6f, y - 2.8f, 14.6f * std::max(4, std::min(100, percent)) / 100, 5.6f, c);
	}

	void spinner(float x, float y, float r)
	{
		moving();
		int now = (int)(SDL_GetTicks() / 90) % 8;
		for (int i = 0; i < 8; i++)
		{
			float a = i * (float)M_PI / 4, k = 1 - ((now - i + 8) % 8) * .11f;
			round(x + r * std::cos(a) - 2.2f, y + r * std::sin(a) - 2.2f, 4.4f, 4.4f, 2.2f, fade(WHITE, k));
		}
	}

	void ring(float x, float y, float size, int percent, Color c)
	{
		auto on = [](float u, float v) { float d = std::hypot(u - .5f, v - .5f); return d > .385f && d < .49f; };
		stamp("ring", x, y, size, 0xFFFFFF26, on);
		int step = std::min(100, percent) / 2;
		if (step <= 0) return;
		stamp("ring" + std::to_string(step), x, y, size, c, [on, step](float u, float v) {
			float a = std::atan2(u - .5f, .5f - v) / (2 * (float)M_PI); // from the top, clockwise
			return on(u, v) && (a < 0 ? a + 1 : a) <= step / 50.f;
		});
	}

	void dice(float x, float y, float size, Color c)
	{
		stamp("dice", x, y, size, c, [](float u, float v) {
			float dx = std::max(0.f, std::fabs(u - .5f) - .28f), dy = std::max(0.f, std::fabs(v - .5f) - .28f);
			if (std::hypot(dx, dy) > .18f) return false;
			const float at[5][2] = { { .27f, .27f }, { .73f, .27f }, { .5f, .5f }, { .27f, .73f }, { .73f, .73f } };
			for (auto& p : at) if (std::hypot(u - p[0], v - p[1]) < .085f) return false;
			return true;
		});
	}

	void toggle(float x, float y, float on)
	{
		round(x, y - 11.5f, 42, 23, 11.5f, 0x3E4551FF);
		round(x, y - 11.5f, 42, 23, 11.5f, fade(BLUE, on));
		round(x + 2 + 19 * on, y - 9.5f, 19, 19, 9.5f, WHITE);
	}

	float button(float x, float y, const std::string& key, const std::string& what)
	{
		bool one = key.size() == 1;
		float px = one ? 11 : 9.5f, w = one ? 18 : width(key, px) + 12;
		round(x, y - 9, w, 18, 9, 0xE2E6EBFF);
		text(x + w / 2, y, key, px, INK, true, MIDDLE);
		return x + w + 6 + text(x + w + 6, y, what, 12, 0xC8CED6FF, false) + 16;
	}

	// --- pictures ---------------------------------------------------------------------------------------------------

	struct Job { std::string name; Make make; unsigned used; };
	static std::mutex lock;
	static std::condition_variable wake;
	static std::deque<Job> jobs;                             // only what is on the screen: see frame()
	static std::vector<std::pair<std::string, Pixels>> done; // waiting for the graphics chip
	static std::set<std::string> asked;
	static std::vector<std::thread> helpers;
	static bool stopping = false;
	static std::unordered_map<std::string, Picture> pictures;
	static size_t bytes = 0;
	static const size_t ROOM = 40 * 1024 * 1024;

	static void helper()
	{
		setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10); // moving through the menu comes first
		for (;;)
		{
			Job j;
			{
				std::unique_lock<std::mutex> l(lock);
				wake.wait(l, [] { return stopping || !jobs.empty(); });
				if (stopping)
					return;
				j = std::move(jobs.front());
				jobs.pop_front();
			}
			Pixels p;
			try { p = j.make(); }
			catch (const std::exception& e) { LOG(LogWarning) << "picture " << j.name << ": " << e.what(); }
			std::lock_guard<std::mutex> l(lock);
			done.push_back(std::make_pair(j.name, std::move(p)));
		}
	}

	void stop()
	{
		{
			std::lock_guard<std::mutex> l(lock);
			stopping = true;
			jobs.clear();
		}
		wake.notify_all();
		for (auto& t : helpers)
			t.join();
		helpers.clear();
	}

	Picture* picture(const std::string& name, const std::function<Make()>& plan)
	{
		auto it = pictures.find(name);
		if (it != pictures.end())
		{
			it->second.used = frames;
			return it->second.ready ? &it->second : nullptr;
		}
		moving();
		std::unique_lock<std::mutex> l(lock);
		if (!asked.insert(name).second)
		{
			for (auto& j : jobs)
				if (j.name == name) j.used = frames;
			return nullptr;
		}
		l.unlock();
		Make make = plan();
		l.lock();
		jobs.push_back({ name, make, frames });
		if (helpers.empty() && !stopping)
			for (int i = 0; i < 2; i++)
				helpers.push_back(std::thread(helper));
		wake.notify_one();
		return nullptr;
	}

	static void remove(std::unordered_map<std::string, Picture>::iterator it)
	{
		bytes -= (size_t)(it->second.w * it->second.h) * 4;
		if (it->second.tex)
			Renderer::destroyTexture(it->second.tex);
		pictures.erase(it);
	}

	void drop(const std::string& start)
	{
		std::vector<std::string> gone;
		for (auto& p : pictures)
			if (p.first.compare(0, start.size(), start) == 0)
				gone.push_back(p.first);
		for (auto& g : gone)
			remove(pictures.find(g));
	}

	void frame()
	{
		S = std::max(.25f, std::min(Renderer::getScreenWidth() / 640.f, Renderer::getScreenHeight() / 480.f));
		sw = Renderer::getScreenWidth() / S;
		unsigned now = SDL_GetTicks();
		static unsigned looked = 0;
		if (!looked || now - looked > 1500)
		{
			looked = std::max(1u, now);
			top = 0;
			std::ifstream f(Utils::FileSystem::getHomePath() + "/.config/quickpanel/conf");
			for (std::string l; std::getline(f, l);)
				if (l.compare(0, 4, "hud=") == 0 && atoi(l.c_str() + 4) > 0)
					top = 21;
		}
		sh = Renderer::getScreenHeight() / S - top;
		if (top > 0)
			rect(0, -top, sw, top, INK);
		step = std::min(.1f, (now - lastTick) / 1000.f);
		lastTick = now;
		frames++;

		std::vector<std::pair<std::string, Pixels>> ready;
		{
			std::lock_guard<std::mutex> l(lock);
			for (auto j = jobs.begin(); j != jobs.end();) // not asked for again: scrolled past
				if (j->used + 2 < frames) { asked.erase(j->name); j = jobs.erase(j); }
				else ++j;
			size_t n = std::min<size_t>(4, done.size()); // a few per frame, so that nothing stutters
			for (size_t i = 0; i < n; i++)
			{
				asked.erase(done[i].first);
				ready.push_back(std::move(done[i]));
			}
			done.erase(done.begin(), done.begin() + n);
		}
		for (auto& r : ready)
		{
			Picture p;
			p.ready = true;
			p.plain = r.second.plain;
			p.used = frames;
			if (r.second)
			{
				p.w = r.second.w;
				p.h = r.second.h;
				p.tex = Renderer::createTexture(Renderer::Texture::RGBA, true, false, p.w, p.h, r.second.px.data());
				bytes += (size_t)(p.w * p.h) * 4;
			}
			auto old = pictures.find(r.first);
			if (old != pictures.end())
				remove(old);
			pictures[r.first] = p;
		}
		while (bytes > ROOM)
		{
			auto oldest = pictures.begin();
			for (auto it = pictures.begin(); it != pictures.end(); ++it)
				if (it->second.used < oldest->second.used)
					oldest = it;
			if (oldest->second.used + 2 >= frames)
				break; // all of it is on the screen
			remove(oldest);
		}
		if (lines.size() > 500)
			for (auto it = lines.begin(); it != lines.end();)
				it = it->second.used + 60 < frames ? lines.erase(it) : std::next(it);
	}

	void forget()
	{
		for (auto& p : pictures)
			if (p.second.tex)
				Renderer::destroyTexture(p.second.tex);
		pictures.clear();
		bytes = 0;
		for (auto& m : masks)
			Renderer::destroyTexture(m.second.tex);
		masks.clear();
		symbol("", 0, nullptr);
		lines.clear();
		std::lock_guard<std::mutex> l(lock);
		for (auto& j : jobs)
			asked.erase(j.name);
		jobs.clear();
	}

	void draw(Picture* p, float x, float y, float w, float h, float alpha, float dark)
	{
		if (!p || !p->tex)
			return;
		if (p->shown < 1)
			moving();
		p->shown = std::min(1.f, p->shown + step * 6);
		unsigned char l = (unsigned char)(255 * (1 - dark));
		Color c = Renderer::convertColor(fade(((Color)l << 24) | ((Color)l << 16) | ((Color)l << 8) | 0xFF, alpha * p->shown));
		std::vector<Vertex> v;
		float X = std::floor(x * S + .5f), Y = std::floor(y * S + .5f);
		quad(v, X, Y, X + std::floor(w * S + .5f), Y + std::floor(h * S + .5f), 0, 0, 1, 1, c, c);
		quads(v, p->tex);
	}

	Pixels load(const std::string& path)
	{
		Pixels p;
		std::ifstream f(path, std::ios::binary);
		std::vector<unsigned char> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		if (data.size() < 32)
			return p;
		size_t w = 0, h = 0;
		p.px = ImageIO::loadFromMemoryRGBA32(data.data(), data.size(), w, h);
		if (p.px.empty() || w > 8192 || h > 8192)
			return Pixels();
		p.w = (int)w;
		p.h = (int)h;
		ImageIO::flipPixelsVert(p.px.data(), w, h);
		return p;
	}

	Pixels part(const Pixels& s, float x, float y, float w, float h, int toW, int toH)
	{
		Pixels d;
		if (!s || toW < 1 || toH < 1 || w <= 0 || h <= 0)
			return d;
		d.w = toW;
		d.h = toH;
		d.px.resize((size_t)(toW * toH) * 4);
		float kx = w / toW, ky = h / toH;
		// how much each source line or column counts for every line or column of the result
		struct Span { int from; std::vector<float> k; };
		auto spans = [](int n, float start, float k, int limit) {
			std::vector<Span> out((size_t)n);
			for (int i = 0; i < n; i++)
			{
				float a = start + i * k, b = a + k;
				if (k < 1) // larger than the original: blend the two nearest
				{
					float c = (a + b) / 2 - .5f, fl = std::floor(c);
					out[i].from = std::max(0, std::min(limit - 1, (int)fl));
					out[i].k = (int)fl < 0 || (int)fl + 1 >= limit ? std::vector<float>(1, 1.f) : std::vector<float>{ 1 - (c - fl), c - fl };
					continue;
				}
				int f = std::max(0, std::min(limit - 1, (int)std::floor(a))), t = std::max(f + 1, std::min(limit, (int)std::ceil(b)));
				out[i].from = f;
				float sum = 0;
				for (int q = f; q < t; q++)
				{
					float c = std::max(.001f, std::min(b, q + 1.f) - std::max(a, (float)q));
					out[i].k.push_back(c);
					sum += c;
				}
				for (auto& q : out[i].k)
					q /= sum;
			}
			return out;
		};
		auto X = spans(toW, x, kx, s.w), Y = spans(toH, y, ky, s.h);
		for (int j = 0; j < toH; j++)
			for (int i = 0; i < toW; i++)
			{
				float c[4] = { 0, 0, 0, 0 };
				for (size_t a = 0; a < Y[j].k.size(); a++)
					for (size_t b = 0; b < X[i].k.size(); b++)
					{
						const unsigned char* q = s.at(X[i].from + (int)b, Y[j].from + (int)a);
						float k = Y[j].k[a] * X[i].k[b], al = k * q[3];
						c[0] += q[0] * al; c[1] += q[1] * al; c[2] += q[2] * al; c[3] += al;
					}
				unsigned char* o = d.at(i, j);
				if (c[3] > 0)
					for (int n = 0; n < 3; n++)
						o[n] = (unsigned char)std::min(255.f, c[n] / c[3] + .5f);
				o[3] = (unsigned char)std::min(255.f, c[3] + .5f);
			}
		return d;
	}

	Pixels fill(const Pixels& p, int w, int h)
	{
		if (!p)
			return Pixels();
		float k = std::min((float)p.w / w, (float)p.h / h), cw = w * k, ch = h * k;
		return part(p, (p.w - cw) / 2, (p.h - ch) / 2, cw, ch, w, h);
	}

	Pixels trimmed(const Pixels& p)
	{
		if (!p)
			return p;
		auto dark = [&](int x, int y) { const unsigned char* q = p.at(x, y); return q[3] < 40 || q[0] + q[1] + q[2] < 78; };
		auto row = [&](int y) { int n = 0; for (int x = 0; x < p.w; x += 2) n += !dark(x, y); return n > p.w / 50; };
		auto col = [&](int x) { int n = 0; for (int y = 0; y < p.h; y += 2) n += !dark(x, y); return n > p.h / 50; };
		int t = 0, b = p.h - 1, l = 0, r = p.w - 1;
		while (t < b && !row(t)) t++;
		while (b > t && !row(b)) b--;
		while (l < r && !col(l)) l++;
		while (r > l && !col(r)) r--;
		if ((t == 0 && l == 0 && b == p.h - 1 && r == p.w - 1) || (float)(r - l) * (b - t) < .5f * p.w * p.h)
			return p; // nothing to cut, or a picture that is simply dark
		int w = r - l + 1, h = b - t + 1;
		return part(p, (float)l, (float)t, (float)w, (float)h, w, h);
	}

	void corners(Pixels& p, float r)
	{
		int n = (int)std::ceil(r);
		for (int y = 0; y < n && y < p.h; y++)
			for (int x = 0; x < n && x < p.w; x++)
			{
				float d = std::hypot(r - x - .5f, r - y - .5f) - r, a = std::max(0.f, std::min(1.f, .5f - d));
				int X = p.w - 1 - x, Y = p.h - 1 - y;
				for (unsigned char* q : { p.at(x, y), p.at(X, y), p.at(x, Y), p.at(X, Y) })
					q[3] = (unsigned char)(q[3] * a);
			}
	}

	void over(Pixels& p, const Pixels& t, int x0, int y0, float alpha)
	{
		for (int y = std::max(0, -y0); y < t.h && y + y0 < p.h; y++)
			for (int x = std::max(0, -x0); x < t.w && x + x0 < p.w; x++)
			{
				const unsigned char* s = t.at(x, y);
				unsigned char* d = p.at(x + x0, y + y0);
				float a = s[3] / 255.f * alpha;
				for (int n = 0; n < 3; n++)
					d[n] = (unsigned char)(d[n] * (1 - a) + s[n] * a + .5f);
				d[3] = (unsigned char)std::min(255.f, d[3] + (255 - d[3]) * a);
			}
	}

	void darken(Pixels& p, float how) // towards the background colour
	{
		const float to[3] = { 11, 14, 19 };
		for (size_t i = 0; i < p.px.size(); i += 4)
			for (int n = 0; n < 3; n++)
				p.px[i + n] = (unsigned char)(p.px[i + n] * (1 - how) + to[n] * how);
	}

	void blur(Pixels& p, int r)
	{
		if (!p || r < 1)
			return;
		for (int pass = 0; pass < 4; pass++) // left-right, up-down, twice: close to a real blur
		{
			bool across = pass % 2 == 0;
			int n = across ? p.w : p.h, m = across ? p.h : p.w;
			std::vector<unsigned char> src = p.px;
			auto at = [&](int i, int j) { return (size_t)(across ? j * p.w + i : i * p.w + j) * 4; };
			for (int j = 0; j < m; j++)
				for (int c = 0; c < 4; c++)
				{
					int sum = 0;
					for (int k = -r; k <= r; k++)
						sum += src[at(std::max(0, std::min(n - 1, k)), j) + c];
					for (int i = 0; i < n; i++)
					{
						p.px[at(i, j) + c] = (unsigned char)(sum / (2 * r + 1));
						sum += src[at(std::min(n - 1, i + r + 1), j) + c] - src[at(std::max(0, i - r), j) + c];
					}
				}
		}
	}
}
