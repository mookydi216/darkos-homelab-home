#include "home/Rows.h"
#include "home/Games.h"

#include "guis/GuiTextEditPopupKeyboard.h"
#include "Log.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "Window.h"

#include <condition_variable>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char** environ;
using namespace Paint;

namespace Panel
{
	struct Question { std::vector<std::string> args; std::string typed; std::weak_ptr<int> who; Answer answer; std::vector<std::string> lines; };
	// never taken down: the helper still waits on them when the program ends, which would wait for the helper in turn
	static std::mutex& lock = *new std::mutex();
	static std::condition_variable& wake = *new std::condition_variable();
	static std::deque<Question>& questions = *new std::deque<Question>();
	static std::deque<Question>& answers = *new std::deque<Question>();
	static std::string& doing = *new std::string();
	static bool running = false;

	static std::string program()
	{
		const char* own = getenv("HOMELAB_QP"); // for tests
		return own ? own : Utils::FileSystem::getHomePath() + "/quickpanel/qp";
	}

	bool there() { return !access(program().c_str(), X_OK); }

	bool homelab()
	{
		for (auto& d : { std::string("/roms/homelab-retro"), std::string("/roms2/homelab-retro"), Utils::FileSystem::getHomePath() + "/homelab-retro" })
		{
			std::string t = Utils::FileSystem::readAllText(d + "/retro-sync-state.json");
			size_t a = t.find("\"token\"");
			if (a == std::string::npos || (a = t.find('"', t.find(':', a))) == std::string::npos)
				continue;
			if (a + 1 < t.size() && t[a + 1] != '"')
				return true;
		}
		return false;
	}

	void open()
	{
		if (system("sudo -n systemctl kill -s USR1 --kill-who=main quickpanel >/dev/null 2>&1 &")) {}
	}

	static void run(Question& q)
	{
		std::vector<std::string> a;
		const std::string page = q.args.size() > 1 ? q.args[1] : "";
		std::string sub = "QP_PAGE=", qp = "QP=" + program();
		if (page.compare(0, 2, "p:") == 0 || page.compare(0, 7, "homelab") == 0)
		{
			// a page of one of its extras, which are programs of their own
			std::string name = page[0] == 'h' ? "_homelab" : page.substr(2), in;
			size_t s = page[0] == 'h' ? page.find('/') : name.find('/');
			if (s != std::string::npos) in = page[0] == 'h' ? page.substr(s + 1) : name.substr(s + 1);
			if (page[0] != 'h') name = name.substr(0, s);
			if (name.find("..") != std::string::npos) return;
			std::string value = q.args.size() > 3 ? q.args[3] : q.typed;
			sub += in;
			a = { Utils::FileSystem::getParent(program()) + "/plugins/" + name + "/run", q.args[0], in, q.args.size() > 2 ? q.args[2] : "", q.typed.empty() ? value : "" };
			q.typed = value;
		}
		else
		{
			if (!getenv("HOMELAB_QP"))
				a = { "sudo", "-n", "--preserve-env=QP_VALUE" };
			a.push_back(program());
			a.insert(a.end(), q.args.begin(), q.args.end());
		}
		std::vector<char*> av, ev;
		for (auto& s : a) av.push_back((char*)s.c_str());
		av.push_back(nullptr);
		std::string typed = "QP_VALUE=" + q.typed; // a password never stands in a command line, others could read it there
		for (char** e = environ; *e; e++)
			if (strncmp(*e, "QP_VALUE=", 9) && strncmp(*e, "LD_PRELOAD=", 11) && strncmp(*e, "QP=", 3) && strncmp(*e, "QP_PAGE=", 8))
				ev.push_back(*e);
		if (!q.typed.empty()) ev.push_back((char*)typed.c_str());
		ev.push_back((char*)sub.c_str());
		ev.push_back((char*)qp.c_str());
		ev.push_back(nullptr);

		int p[2];
		if (pipe2(p, O_CLOEXEC))
			return;
		posix_spawn_file_actions_t f;
		posix_spawn_file_actions_init(&f);
		posix_spawn_file_actions_adddup2(&f, p[1], 1);
		posix_spawn_file_actions_addopen(&f, 0, "/dev/null", O_RDONLY, 0);
		posix_spawn_file_actions_addopen(&f, 2, "/dev/null", O_WRONLY, 0);
		pid_t pid;
		int bad = posix_spawnp(&pid, av[0], &f, nullptr, av.data(), ev.data());
		posix_spawn_file_actions_destroy(&f);
		::close(p[1]);
		if (!bad)
		{
			FILE* in = fdopen(p[0], "r");
			char l[2048];
			while (in && fgets(l, sizeof l, in))
			{
				l[strcspn(l, "\r\n")] = 0;
				if (!strncmp(l, "B\t", 2))
				{
					std::lock_guard<std::mutex> g(lock);
					doing = l + 2;
				}
				else if (*l)
					q.lines.push_back(l);
			}
			if (in) fclose(in);
			waitpid(pid, nullptr, 0);
		}
		else
			::close(p[0]);
	}

	static void worker()
	{
		for (;;)
		{
			Question q;
			{
				std::unique_lock<std::mutex> l(lock);
				wake.wait(l, [] { return !questions.empty(); });
				q = std::move(questions.front());
				questions.pop_front();
				doing.clear();
			}
			run(q);
			std::lock_guard<std::mutex> l(lock);
			doing.clear();
			answers.push_back(std::move(q));
		}
	}

	void ask(const std::vector<std::string>& args, const std::string& typed, const std::weak_ptr<int>& who, const Answer& answer)
	{
		std::lock_guard<std::mutex> l(lock);
		if (args.size() == 4 && args[0] == "set") // a slider on the move: only its newest place counts
			for (auto it = questions.begin(); it != questions.end();)
				it = it->args.size() == 4 && it->args[0] == "set" && it->args[1] == args[1] && it->args[2] == args[2] ? questions.erase(it) : std::next(it);
		Question q;
		q.args = args;
		q.typed = typed;
		q.who = who;
		q.answer = answer;
		questions.push_back(std::move(q));
		if (!running)
		{
			running = true;
			std::thread(worker).detach();
		}
		wake.notify_one();
	}

	void deliver()
	{
		std::deque<Question> now;
		{
			std::lock_guard<std::mutex> l(lock);
			now.swap(answers);
		}
		for (auto& q : now)
			if (!q.who.expired())
				q.answer(q.lines);
	}

	std::string step()
	{
		std::lock_guard<std::mutex> l(lock);
		return doing;
	}
}

// --- the kinds of lines ---------------------------------------------------------------------------------------------

static Setting line(Setting::Kind k, const std::string& l, const std::string& r, const std::string& n)
{
	Setting s;
	s.kind = k;
	s.label = l;
	s.right = r;
	s.note = n;
	s.value = 0;
	return s;
}
Setting Setting::head(const std::string& l) { return line(HEAD, l, "", ""); }
Setting Setting::info(const std::string& l, const std::string& r, const std::string& n) { return line(INFO, l, r, n); }
Setting Setting::action(const std::string& l, const std::function<void()>& f, const std::string& r, const std::string& n) { Setting s = line(ACTION, l, r, n); s.act = f; return s; }
Setting Setting::page(const std::string& l, const std::function<void()>& f, const std::string& r, const std::string& n) { Setting s = line(PAGE, l, r, n); s.act = f; return s; }
Setting Setting::toggle(const std::string& l, bool on, const std::function<void(int)>& f, const std::string& n) { Setting s = line(SWITCH, l, "", n); s.value = on; s.change = f; return s; }
Setting Setting::choice(const std::string& l, const std::vector<std::string>& o, int at, const std::function<void(int)>& f, const std::string& n)
{
	Setting s = line(CHOICE, l, "", n);
	s.options = o;
	s.value = std::max(0, std::min((int)o.size() - 1, at));
	s.change = f;
	return s;
}
Setting Setting::slider(const std::string& l, int p, const std::function<void(int)>& f, const std::string& n) { Setting s = line(SLIDER, l, "", n); s.value = p; s.change = f; return s; }

// --- the list -------------------------------------------------------------------------------------------------------

RowList::RowList(Window* w) : mWindow(w), mAlive(std::make_shared<int>(0)), mBusy(0) {}

static bool stops(const Setting& s) { return s.kind != Setting::HEAD; }

float RowList::height(const Setting& s) { return s.kind == Setting::HEAD ? 34 : !s.picture.empty() ? 70 : s.note.empty() ? 48 : 58; }

void RowList::open(const std::string& t, const std::function<Settings_()>& make) { mStack.clear(); mAlive = std::make_shared<int>(0); mBusy = 0; push(t, make); }
void RowList::openPanel(const std::string& p, const std::string& t) { mStack.clear(); mAlive = std::make_shared<int>(0); mBusy = 0; pushPanel(p, t); }

void RowList::push(const std::string& t, const std::function<Settings_()>& make)
{
	mStack.push_back(Level{ t, "", make, Settings_(), 0, 0, false, std::map<std::string, float>() });
	load(mStack.back());
	step(0);
}

// What the Homelab's pages said last time. They take a second or more to answer: this shows until they have.
static std::map<std::string, std::vector<std::string>>& said = *new std::map<std::string, std::vector<std::string>>();
static std::string saidFile() { return Utils::FileSystem::getHomePath() + "/.cache/homelab-pc/homelab"; }

static void keep(const std::string& page, const std::vector<std::string>& lines)
{
	if (page.compare(0, 7, "homelab") != 0 || page == "homelab/find" || lines.empty())
		return;
	auto& old = said[page];
	if (old == lines)
		return;
	old = lines;
	if (page != "homelab") // only the first page is kept for the next start
		return;
	std::string t;
	for (auto& x : lines) t += x + "\n";
	Utils::FileSystem::createDirectory(Utils::FileSystem::getParent(saidFile()));
	Utils::FileSystem::writeAllText(saidFile(), t);
}

static const std::vector<std::string>& lastSaid(const std::string& page)
{
	auto& l = said[page];
	if (l.empty() && page == "homelab")
		for (auto& x : Utils::String::split(Utils::FileSystem::readAllText(saidFile()), '\n'))
			if (!x.empty()) l.push_back(x);
	return l;
}

void RowList::pushPanel(const std::string& p, const std::string& t)
{
	mStack.push_back(Level{ t, p, nullptr, Settings_(), 0, 0, true, std::map<std::string, float>() });
	const auto& last = lastSaid(p);
	if (!last.empty())
		read(p, last);
	load(mStack.back());
}

void RowList::load(Level& l)
{
	if (l.make)
	{
		l.rows = l.make();
		l.at = std::max(0, std::min(l.at, (int)l.rows.size() - 1));
		return;
	}
	std::string page = l.panel;
	Panel::ask({ "page", page }, "", mAlive, [this, page](const std::vector<std::string>& a) { keep(page, a); read(page, a); });
}

void RowList::reload()
{
	if (!mStack.empty())
		load(mStack.back());
}

bool RowList::back()
{
	if (mStack.size() < 2)
		return false;
	mStack.pop_back();
	load(mStack.back());
	return true;
}

const std::string& RowList::title() const { static const std::string none; return mStack.empty() ? none : mStack.back().title; }

void RowList::read(const std::string& panel, const std::vector<std::string>& lines)
{
	Level* l = nullptr;
	for (auto& x : mStack)
		if (x.panel == panel)
			l = &x;
	if (!l)
		return;
	std::string before = l->at < (int)l->rows.size() ? l->rows[l->at].id : "";
	l->loading = false;
	l->rows.clear();
	for (auto& text : lines)
	{
		std::vector<std::string> f;
		size_t a = 0;
		for (size_t b; (b = text.find('\t', a)) != std::string::npos; a = b + 1)
			f.push_back(text.substr(a, b - a));
		f.push_back(text.substr(a));
		f.resize(std::max<size_t>(f.size(), 7));
		const std::string& k = f[0];
		if (k == "TITLE") { l->title = f[1]; continue; }
		Setting s = line(Setting::INFO, f[2], "", "");
		s.id = f[1];
		if (k == "H") s = Setting::head(f[1]);
		else if (k == "I") s = Setting::info(f[1], f[2], f[3]);
		else if (k == "W") { s.kind = Setting::SWITCH; s.value = f[3] == "1"; s.note = f[4]; }
		else if (k == "S") { s.kind = Setting::SLIDER; s.value = atoi(f[3].c_str()); s.note = f[5]; }
		else if (k == "C" || k == "T")
		{
			s.kind = Setting::CHOICE;
			s.options = Utils::String::split(f[4], ',');
			s.value = atoi(f[3].c_str());
			s.note = f[5];
			if (s.value < 0 || s.value >= (int)s.options.size()) s.value = 0;
		}
		else if (k == "P") // the panel's music player, as lines
		{
			int at = 0, len = 0, state = 0, mixed = 0, again = 0;
			sscanf(f[4].c_str(), "%d,%d,%d,%d,%d", &at, &len, &state, &mixed, &again);
			char t[40] = "";
			if (len > 0) snprintf(t, sizeof t, "%d:%02d of %d:%02d", at / 60, at % 60, len / 60, len % 60);
			l->rows.push_back(Setting::info(f[2], t, f[3]));
			auto add = [&](const char* id, const char* label, const char* right) { Setting q = line(Setting::ACTION, label, right, ""); q.id = id; l->rows.push_back(q); };
			add("toggle", state ? "Pause" : "Play", "");
			add("next", "Next song", "");
			add("prev", "Song before", "");
			add("shuffle", "Mixed", mixed ? "On" : "Off");
			add("repeat", "Repeat", again == 2 ? "This song" : again ? "All" : "Off");
			continue;
		}
		else if (k == "A" || k == "K" || k == "G") { s.kind = k == "A" ? Setting::ACTION : k == "K" ? Setting::TEXT : Setting::PAGE; s.right = f[3]; s.note = f[4]; }
		else continue;
		if (s.kind == Setting::SLIDER && s.label.empty())
			s.label = !l->rows.empty() && l->rows.back().kind == Setting::HEAD ? l->rows.back().label : s.id;
		// "Brightness" as a heading above a slider of the same name says it twice
		if (s.kind == Setting::SLIDER && !l->rows.empty() && l->rows.back().kind == Setting::HEAD && l->rows.back().label == s.label)
			l->rows.pop_back();
		l->rows.push_back(s);
	}
	if (l->rows.empty())
		l->rows.push_back(Setting::info("Nothing to show", "", "The quick panel did not answer"));
	l->at = std::min(l->at, (int)l->rows.size() - 1);
	for (size_t i = 0; i < l->rows.size(); i++)
		if (!before.empty() && l->rows[i].id == before)
			l->at = (int)i;
	step(0);
}

void RowList::send(const Setting& s, const std::string& value, const std::string& typed)
{
	std::string page = mStack.back().panel;
	std::vector<std::string> a = { "set", page, s.id };
	if (!value.empty())
		a.push_back(value);
	mBusy++;
	mBusyId = s.id;
	Panel::ask(a, typed, mAlive, [this, page](const std::vector<std::string>& lines) {
		mBusy = std::max(0, mBusy - 1);
		std::string next;
		bool again = lines.empty();
		for (auto& l : lines)
		{
			if (l[0] == 'M' && l.size() > 2) Page::say(l.substr(2));
			else if (l[0] == 'P' && l.size() > 2) next = l.substr(2);
			else if (l[0] == 'R') again = true;
			else if (l[0] == 'D' && l.size() > 2) Panel::ask({ "do", l.substr(2) }, "", mAlive, [](const std::vector<std::string>&) {});
			else if (l[0] == '{')
			{
				size_t e = l.find("\"error\"");
				if (e != std::string::npos && (e = l.find('"', l.find(':', e))) != std::string::npos)
					Page::say(l.substr(e + 1, l.find('"', e + 1) - e - 1));
				again = true;
			}
		}
		if (!next.empty())
		{
			pushPanel(next.substr(0, next.find('\t')), "");
			return;
		}
		if (again)
			for (auto& x : mStack)
				if (x.panel == page)
					load(x);
	});
}

void RowList::step(int by)
{
	if (mStack.empty() || mStack.back().rows.empty())
		return;
	Level& l = mStack.back();
	int n = (int)l.rows.size(), i = l.at, dir = by < 0 ? -1 : 1;
	if (by)
		for (int k = i + dir; k >= 0 && k < n; k += dir)
			if (stops(l.rows[k])) { i = k; break; }
	if (!stops(l.rows[i]))
		for (int k = 0; k < n; k++)
			if (stops(l.rows[k])) { i = k; break; }
	l.at = i;
}

std::string RowList::okText() const
{
	if (mStack.empty() || mStack.back().rows.empty())
		return "";
	switch (mStack.back().rows[mStack.back().at].kind)
	{
	case Setting::SWITCH: case Setting::CHOICE: return "Change";
	case Setting::PAGE: return "Open";
	case Setting::TEXT: return "Type";
	case Setting::ACTION: return "Select";
	default: return "";
	}
}

bool RowList::press(Page::Key k)
{
	if (mStack.empty())
		return false;
	Level& l = mStack.back();
	if (k == Page::BACK)
		return back();
	if (l.rows.empty())
		return false;
	Setting& s = l.rows[l.at];
	bool remote = !l.panel.empty();
	switch (k)
	{
	case Page::UP: step(-1); return true;
	case Page::DOWN: step(1); return true;
	case Page::LEFT:
	case Page::RIGHT:
		if (s.kind != Setting::SLIDER)
			return false;
		s.value = std::max(0, std::min(100, s.value + (k == Page::LEFT ? -5 : 5)));
		if (remote) send(s, std::to_string(s.value), "");
		else if (s.change) s.change(s.value);
		return true;
	case Page::OK:
		break;
	default:
		return false;
	}

	std::string page = l.panel;
	switch (s.kind)
	{
	case Setting::SWITCH:
		s.value = !s.value;
		if (remote) send(s, s.value ? "1" : "0", "");
		else if (s.change)
		{
			auto f = s.change;
			int v = s.value;
			f(v); // may make the list anew
		}
		break;
	case Setting::CHOICE:
	{
		std::vector<Sheet::Item> items;
		std::weak_ptr<int> alive = mAlive;
		for (int i = 0; i < (int)s.options.size(); i++)
		{
			Setting now = s;
			items.push_back(Sheet::Item(s.options[i], [this, alive, now, i, remote] {
				if (alive.expired())
					return;
				if (remote) send(now, std::to_string(i), "");
				else if (now.change) now.change(i);
				if (!mStack.empty() && mStack.back().at < (int)mStack.back().rows.size() && mStack.back().rows[mStack.back().at].label == now.label)
					mStack.back().rows[mStack.back().at].value = i;
			}, "", i == s.value));
		}
		mWindow->pushGui(new Sheet(mWindow, s.label, items, s.value));
		break;
	}
	case Setting::TEXT:
	{
		Setting now = s;
		std::weak_ptr<int> alive = mAlive;
		mWindow->pushGui(new GuiTextEditPopupKeyboard(mWindow, s.label, "", [this, alive, now, remote](const std::string& t) {
			if (alive.expired() || t.empty())
				return;
			if (remote) send(now, "", t);
			else if (now.typed) now.typed(t);
		}, false));
		break;
	}
	case Setting::PAGE:
		if (remote) pushPanel(s.id, s.label);
		else if (s.act) { auto f = s.act; f(); }
		break;
	case Setting::ACTION:
		if (remote) send(s, "", "");
		else if (s.act) { auto f = s.act; f(); }
		break;
	default:
		break;
	}
	return true;
}

void RowList::update(int ms)
{
	Panel::deliver();
	for (auto& l : mStack)
		for (auto& r : l.rows)
			if (r.kind == Setting::SWITCH)
			{
				auto it = l.on.insert(std::make_pair(r.id + r.label, (float)r.value)).first;
				float to = (float)r.value;
				it->second += (to - it->second) * std::min(1.f, ms * .016f);
			}
}

void RowList::draw(float x, float y, float w, float h, bool active)
{
	if (mStack.empty())
		return;
	Level& l = mStack.back();
	if (l.loading && l.rows.empty())
	{
		spinner(x + w / 2, y + h / 2 - 20, 13);
		return;
	}
	float at = 0, sel = 0, selH = 0, all = 0;
	for (size_t i = 0; i < l.rows.size(); i++)
	{
		if ((int)i == l.at) { sel = all; selH = height(l.rows[i]); }
		all += height(l.rows[i]) + 4;
	}
	float to = std::max(0.f, std::min(sel - (h - selH) / 2, all - h));
	l.scroll = Page::animated() ? l.scroll + (to - l.scroll) * .25f : to;
	clip(x - 6, y - 2, w + 12, h + 2);
	at = y - l.scroll;
	for (size_t i = 0; i < l.rows.size(); i++)
	{
		Setting& s = l.rows[i];
		float rh = height(s), top = at;
		at += rh + 4;
		if (top + rh < y - 10 || top > y + h + 10)
			continue;
		float mid = top + rh / 2, right = x + w - 16;
		if (s.kind == Setting::HEAD)
		{
			text(x + 16, top + rh - 11, s.label, 12.5f, MUTE);
			continue;
		}
		bool on = active && (int)i == l.at;
		if (on)
			round(x, top, w, rh, 8, 0x1E232CFF);
		float room = w - 32;
		std::string r = s.kind == Setting::CHOICE ? (s.options.empty() ? "" : s.options[s.value]) : s.right;
		bool busy = mBusy > 0 && s.id == mBusyId && !s.id.empty() && s.kind != Setting::SLIDER;
		if (busy)
		{
			spinner(right - 8, mid, 7);
			std::string d = Panel::step();
			room -= 24 + (d.empty() ? 0 : text(right - 24, mid, d, 12.5f, MUTE, false, UNTIL) + 10);
		}
		else if (s.kind == Setting::SWITCH)
		{
			auto it = l.on.find(s.id + s.label);
			toggle(right - 42, mid, it == l.on.end() ? (float)s.value : it->second);
			room -= 56;
		}
		else if (s.kind == Setting::SLIDER)
		{
			float sw = std::min(180.f, w * .44f), sx = right - sw;
			round(sx, mid - 2, sw, 4, 2, 0x525A66FF);
			round(sx, mid - 2, std::max(4.f, sw * s.value / 100), 4, 2, WHITE);
			round(sx + (sw - 18) * s.value / 100, mid - 9, 18, 18, 9, WHITE);
			room -= sw + 14;
		}
		else
		{
			if (s.kind == Setting::PAGE)
			{
				text(right, mid - 1, "›", 17, MUTE, true, UNTIL);
				right -= 14;
				room -= 14;
			}
			if (!r.empty())
				room -= text(right, mid, r, 14, MUTE, false, UNTIL, w * (s.kind == Setting::INFO ? .62f : .5f)) + 12;
		}
		float from = x + 16;
		if (!s.picture.empty())
		{
			Paint::draw(Games::file(s.picture, 72, 54, 5), from, mid - 27, 72, 54, 1);
			from += 86;
			room -= 86;
		}
		text(from, s.note.empty() ? mid : mid - 9, s.label, 15, s.kind == Setting::INFO ? SOFT : WHITE, true, FROM, room);
		if (!s.note.empty())
			text(from, mid + 11, s.note, 11.5f, MUTE, false, FROM, room);
	}
	unclip();
	if (all > h + 4) // how far down
	{
		if (l.scroll > 1) gradient(x - 6, y - 2, w + 12, 14, INK, fade(INK, 0));
		if (l.scroll < all - h - 6) gradient(x - 6, y + h - 26, w + 12, 26, fade(INK, 0), INK);
		float k = h / all, bar = std::max(24.f, h * k);
		round(x + w + 7, y + (h - bar) * (l.scroll / std::max(1.f, all - h)), 3, bar, 1.5f, 0x474E5AFF);
	}
}
