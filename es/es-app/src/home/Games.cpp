#include "home/Games.h"

#include "FileData.h"
#include "Gamelist.h"
#include "Log.h"
#include "Settings.h"
#include "SystemData.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"

#include <rapidjson/document.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <set>
#include <sstream>
#include <memory>
#include <functional>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace fs = Utils::FileSystem;

// --- own settings ---------------------------------------------------------------------------------------------------

namespace Conf
{
	static std::map<std::string, std::string> all;
	static bool have = false;

	std::string folder() { return fs::getHomePath() + "/.config/homelab-home"; }

	static void readAll()
	{
		if (have)
			return;
		have = true;
		std::ifstream f(folder() + "/conf");
		for (std::string l; std::getline(f, l);)
		{
			size_t e = l.find('=');
			if (e != std::string::npos)
				all[l.substr(0, e)] = l.substr(e + 1);
		}
	}

	static std::string plain(const std::string& key) { return Utils::String::replace(key, "=", "\x01"); } // a file's name may have one

	std::string get(const std::string& key, const std::string& otherwise)
	{
		readAll();
		auto it = all.find(plain(key));
		return it == all.end() ? otherwise : it->second;
	}

	bool on(const std::string& key, bool otherwise) { return get(key, otherwise ? "1" : "0") == "1"; }

	void set(const std::string& key, const std::string& value)
	{
		readAll();
		if (value.empty())
			all.erase(plain(key));
		else
			all[plain(key)] = Utils::String::replace(value, "\n", " ");
		fs::createDirectory(fs::getHomePath() + "/.config");
		fs::createDirectory(folder());
		std::string t = folder() + "/conf.new";
		bool good;
		{
			std::ofstream f(t);
			for (auto& k : all)
				f << k.first << '=' << k.second << '\n';
			f.flush();
			good = f.good();
		}
		if (!good || rename(t.c_str(), (folder() + "/conf").c_str()))
			LOG(LogError) << "the settings could not be written";
	}
}

namespace Games
{
	static std::vector<std::unique_ptr<Game>> owned;
	static std::vector<std::unique_ptr<Console>> ownedConsoles;
	static std::vector<Console*> shown;
	static List everything;
	static std::unordered_map<std::string, Game*> byPath;
	static std::map<std::string, double> minutes; // "system/rom" -> played, from Homelab Retro
	static std::map<std::string, std::vector<std::string>> groups;

	std::string Game::path() const { return file->getPath(); }

	char Game::letter() const
	{
		char c = sort.empty() ? '#' : (char)toupper(sort[0]);
		return c >= 'A' && c <= 'Z' ? c : '#';
	}

	// "Grandia (USA) (Disc 1) [!]" -> "Grandia"
	static std::string clean(const std::string& name)
	{
		std::string o;
		int deep = 0;
		for (char c : name)
		{
			if (c == '(' || c == '[') deep++;
			else if ((c == ')' || c == ']') && deep) deep--;
			else if (!deep) o += c;
		}
		while (!o.empty() && strchr(" -_.", o.back())) o.pop_back();
		size_t s = o.find_first_not_of(' ');
		o = s == std::string::npos ? name : o.substr(s);
		// "Chase the Express - CD1", "Riven Disc 2"
		std::string l = Utils::String::toLower(o);
		for (const char* w : { " - cd", " cd", " - disc ", " disc ", " - disk ", " disk " })
		{
			size_t at = l.rfind(w), n = strlen(w);
			if (at != std::string::npos && at > 2 && at + n < l.size() && l.size() - at - n <= 2 && isdigit((unsigned char)l[at + n]))
				return o.substr(0, at);
		}
		return o;
	}

	static std::string sortable(const std::string& t)
	{
		std::string s = Utils::String::toLower(t);
		for (const char* a : { "the ", "a ", "an " })
			if (s.compare(0, strlen(a), a) == 0 && s.size() > strlen(a))
				return s.substr(strlen(a));
		return s;
	}

	static std::string same(const std::string& t) // equal for names that differ only in signs and capitals
	{
		std::string o;
		for (unsigned char c : sortable(t))
			if (isalnum(c) || c > 127)
				o += (char)c;
		return o.empty() ? t : o;
	}

	static int worth(FileData* f) // which version of a game to start: the played one, a list of discs, a finished western release
	{
		std::string n = Utils::String::toLower(fs::getFileName(f->getPath()));
		auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
		int v = 0;
		if (!f->getMetadata("lastplayed").empty()) v += 1000;
		if (f->getFavorite()) v += 500;
		if (n.size() > 4 && n.substr(n.size() - 4) == ".m3u") v += 200;
		if (has("(usa") || has("(world") || has("(u)") || has("(en")) v += 40;
		if (has("(europe") || has("(e)")) v += 30;
		if (has("beta") || has("proto") || has("demo") || has("sample") || has("hack") || has("(pirate") || has("[b")) v -= 100;
		if (has("disc 1") || has("cd1") || has("disk 1")) v += 5;
		return v;
	}

	static std::string retroFolder()
	{
		for (auto& d : { std::string("/roms/homelab-retro"), std::string("/roms2/homelab-retro"), fs::getHomePath() + "/homelab-retro" })
			if (fs::exists(d + "/retro-sync-state.json"))
				return d;
		return "";
	}

	static void readMinutes()
	{
		minutes.clear();
		std::string d = retroFolder();
		if (d.empty())
			return;
		std::ifstream f(d + "/retro-sync-state.json");
		std::stringstream s;
		s << f.rdbuf();
		rapidjson::Document j;
		j.Parse(s.str().c_str());
		if (j.HasParseError() || !j.IsObject() || !j.HasMember("playtime") || !j["playtime"].IsObject())
			return;
		for (auto it = j["playtime"].MemberBegin(); it != j["playtime"].MemberEnd(); ++it)
			if (it->value.IsNumber())
				minutes[it->name.GetString()] = it->value.GetDouble();
	}

	static std::string groupFolder() { return fs::getHomePath() + "/.emulationstation/collections"; }
	static std::string groupFile(const std::string& n) { return groupFolder() + "/custom-" + n + ".cfg"; }

	static void readGroups()
	{
		groups.clear();
		DIR* d = opendir(groupFolder().c_str());
		if (!d)
			return;
		while (dirent* e = readdir(d))
		{
			std::string n = e->d_name;
			if (n.compare(0, 7, "custom-") || n.size() < 12 || n.substr(n.size() - 4) != ".cfg")
				continue;
			auto& g = groups[n.substr(7, n.size() - 11)];
			std::ifstream f(groupFolder() + "/" + n);
			for (std::string l; std::getline(f, l);)
				if (!l.empty())
					g.push_back(l);
		}
		closedir(d);
	}

	static unsigned reads = 0;
	unsigned version() { return reads; }

	static void counted(Game* g)
	{
		g->played.clear();
		g->count = 0;
		for (auto f : g->versions)
		{
			std::string when = f->getMetadata("lastplayed");
			if (when.size() == 15 && when > g->played)
				g->played = when;
			g->count += f->getMetadata().getInt("playcount");
		}
	}

	void played(Game* g)
	{
		counted(g);
		readMinutes();
	}

	void read()
	{
		reads++;
		owned.clear(); ownedConsoles.clear(); shown.clear(); everything.clear(); byPath.clear();
		readMinutes();
		readGroups();
		bool tidy = Conf::on("tidy", true), hiddenToo = Settings::getInstance()->getBool("ShowHiddenFiles");
		auto away = Utils::String::split(Settings::getInstance()->getString("HiddenSystems"), ';');

		for (auto s : SystemData::sSystemVector)
		{
			if (s->isCollection() || s->isGroupSystem() || !s->isGameSystem() || s->getName() == "options" || s->getName() == "retropie")
				continue;
			if (std::find(away.begin(), away.end(), s->getName()) != away.end())
				continue;
			std::unique_ptr<Console> c(new Console());
			c->system = s;
			c->id = s->getName();
			c->name = s->getFullName();
			std::unordered_map<std::string, Game*> known;
			for (auto f : s->getRootFolder()->getFilesRecursive(GAME))
			{
				if (f->getPath().find("/.hidden/") != std::string::npos)
					continue; // the single discs behind a .m3u
				bool hide = f->getHidden();
				if (hide && !hiddenToo)
					continue;
				std::string title = clean(f->getName());
				std::string key = tidy ? same(title) : f->getPath();
				Game*& g = known[key];
				if (!g)
				{
					owned.push_back(std::unique_ptr<Game>(new Game()));
					g = owned.back().get();
					g->console = c.get();
					g->file = f;
					g->title = tidy ? title : f->getName();
					g->sort = sortable(g->title);
					c->games.push_back(g);
				}
				g->versions.push_back(f);
				if (worth(f) > worth(g->file))
					g->file = f;
				byPath[f->getPath()] = g;
				g->favourite |= f->getFavorite();
				g->hidden |= hide;
			}
			if (c->games.empty())
				continue;
			sort(c->games, BY_NAME);
			for (auto g : c->games)
			{
				counted(g);
				// chosen by hand on the game's page
				std::string v = Conf::get("version:" + g->console->id + ":" + g->sort);
				for (auto f : g->versions)
					if (!v.empty() && fs::getFileName(f->getPath()) == v)
						g->file = f;
				everything.push_back(g);
			}
			shown.push_back(c.get());
			ownedConsoles.push_back(std::move(c));
		}
		sort(everything, BY_NAME);
		LOG(LogInfo) << "home: " << everything.size() << " games on " << shown.size() << " consoles";
	}

	const std::vector<Console*>& consoles() { return shown; }
	const List& all() { return everything; }

	Game* find(const std::string& path)
	{
		auto it = byPath.find(path);
		return it == byPath.end() ? nullptr : it->second;
	}

	void sort(List& l, Sort by)
	{
		std::stable_sort(l.begin(), l.end(), [by](const Game* a, const Game* b) {
			if (by == BY_PLAYED && a->played != b->played) return a->played > b->played;
			if (by == BY_COUNT && a->count != b->count) return a->count > b->count;
			char x = a->letter(), y = b->letter();
			if (x != y) return y == '#' ? false : x == '#' ? true : x < y; // numbers and signs first
			return a->sort < b->sort;
		});
	}

	static List some(unsigned most, const std::function<bool(const Game*)>& want)
	{
		List l;
		for (auto g : everything)
			if (want(g))
				l.push_back(g);
		if (most && l.size() > most)
			l.resize(most);
		return l;
	}

	List recent(unsigned most)
	{
		List l = some(0, [](const Game* g) { return !g->played.empty(); });
		sort(l, BY_PLAYED);
		if (l.size() > most)
			l.resize(most);
		return l;
	}

	List favourites() { return some(0, [](const Game* g) { return g->favourite; }); }

	List neverPlayed(unsigned most)
	{
		// a handful from all over the library, another one every day
		List l = some(0, [](const Game* g) { return g->played.empty() && !g->count; });
		if (l.size() <= most)
			return l;
		unsigned long long k = (unsigned long long)(time(nullptr) / 86400) * 2654435761ULL + 1;
		List o;
		std::set<size_t> used;
		while (o.size() < most)
		{
			k = k * 6364136223846793005ULL + 1442695040888963407ULL;
			size_t i = (size_t)(k >> 33) % l.size();
			if (used.insert(i).second)
				o.push_back(l[i]);
		}
		return o;
	}

	static std::string stamp(time_t t)
	{
		char b[20];
		struct tm m;
		localtime_r(&t, &m);
		strftime(b, sizeof b, "%Y%m%dT%H%M%S", &m);
		return b;
	}

	List longAgo(unsigned most)
	{
		std::string month = stamp(time(nullptr) - 30 * 86400);
		List l = some(0, [&](const Game* g) { return !g->played.empty() && g->played < month; });
		sort(l, BY_PLAYED);
		if (l.size() > most)
			l.resize(most);
		return l;
	}

	List shortOnes(unsigned most)
	{
		return some(most, [](const Game* g) {
			auto it = minutes.find(g->console->id + "/" + fs::getFileName(g->file->getPath()));
			return it != minutes.end() && g->count >= 2 && it->second >= 2 && it->second / g->count <= 15;
		});
	}

	bool matches(const Game* g, const std::string& text)
	{
		std::string t = Utils::String::toLower(text), n = Utils::String::toLower(g->title);
		std::stringstream s(t);
		for (std::string w; s >> w;)
			if (n.find(w) == std::string::npos)
				return false;
		return true;
	}

	List search(const std::string& text) { return some(0, [&](const Game* g) { return matches(g, text); }); }

	// --- collections ------------------------------------------------------------------------------------------------

	std::vector<std::string> collections()
	{
		std::vector<std::string> o;
		for (auto& g : groups)
			o.push_back(g.first);
		return o;
	}

	List inCollection(const std::string& name)
	{
		List l;
		for (auto& p : groups[name])
		{
			Game* g = find(fs::resolveRelativePath(p, "", true));
			if (!g)
				g = find(p);
			if (g && std::find(l.begin(), l.end(), g) == l.end())
				l.push_back(g);
		}
		return l;
	}

	bool isIn(const std::string& name, const Game* g)
	{
		List l = inCollection(name);
		return std::find(l.begin(), l.end(), g) != l.end();
	}

	static bool write(const std::string& name)
	{
		std::string f = groupFile(name);
		std::ofstream o(f + ".new");
		for (auto& p : groups[name])
			o << p << '\n';
		o.close();
		return o.good() && !rename((f + ".new").c_str(), f.c_str());
	}

	void put(const std::string& name, const Game* g, bool in)
	{
		auto& l = groups[name];
		for (auto f : g->versions)
			l.erase(std::remove(l.begin(), l.end(), f->getPath()), l.end());
		if (in)
			l.push_back(g->path());
		write(name);
	}

	static void enabled(const std::string& name, bool on) // so that the classic menu shows it as well
	{
		auto l = Utils::String::split(Settings::getInstance()->getString("CollectionSystemsCustom"), ',');
		l.erase(std::remove(l.begin(), l.end(), name), l.end());
		if (on)
			l.push_back(name);
		std::string s;
		for (auto& n : l)
			if (!n.empty())
				s += (s.empty() ? "" : ",") + n;
		Settings::getInstance()->setString("CollectionSystemsCustom", s);
		Settings::getInstance()->saveFile();
	}

	bool make(std::string& name)
	{
		std::string n;
		for (char c : name)
			if (!strchr("/\\:*?\"<>|,;=\n\t", c) && (unsigned char)c >= 32)
				n += c;
		n = Utils::String::trim(n);
		if (n.empty() || n[0] == '.' || n.size() > 60)
			return false;
		name = n;
		if (groups.count(n))
			return true;
		fs::createDirectory(groupFolder());
		groups[n];
		if (!write(n))
		{
			groups.erase(n);
			return false;
		}
		enabled(n, true);
		return true;
	}

	void removeCollection(const std::string& name)
	{
		groups.erase(name);
		unlink(groupFile(name).c_str());
		enabled(name, false);
	}

	void set(Game* g, const std::string& what, bool on)
	{
		for (auto f : g->versions)
			if (!on || what != "favorite" || f == g->file)
			{
				f->setMetadata(what, on ? "true" : "false");
				saveToGamelistRecovery(f);
			}
		if (what == "favorite") g->favourite = on;
		if (what == "hidden") g->hidden = on;
	}

	// --- save states of RetroArch -----------------------------------------------------------------------------------

	static std::string emulator(const Game* g)
	{
		std::string e = g->file->getEmulator();
		return e.empty() ? g->file->getSystemEnvData()->getDefaultEmulator() : e;
	}

	static std::string command(const Game* g)
	{
		std::string e = emulator(g), c = g->file->getSystemEnvData()->getEmulatorCommandLine(e);
		return Utils::String::replace(c.empty() ? g->file->getSystemEnvData()->mLaunchCommand : c, "%EMULATOR%", e);
	}

	bool retroarch(const Game* g)
	{
		std::string c = command(g);
		return c.find("/retroarch -L ") != std::string::npos || c.find("/retroarch32 -L ") != std::string::npos;
	}

	static std::string raConfig(const Game* g)
	{
		return fs::getHomePath() + (command(g).find("/retroarch32 ") != std::string::npos ? "/.config/retroarch32/retroarch.cfg" : "/.config/retroarch/retroarch.cfg");
	}

	// The folder RetroArch keeps a game's states (or, with "savefile", its own saves) in: next to the game unless it was
	// told something else. It may also sort them into a folder for each emulator; the one used last counts.
	std::string saveFolder(const Game* g, const std::string& kind)
	{
		std::string dir = fs::getParent(g->path()), stem = fs::getStem(g->path()), own;
		std::ifstream cfg(raConfig(g));
		bool beside = false, sorted = false;
		for (std::string l; std::getline(cfg, l);)
		{
			size_t a = l.find('"'), b = l.rfind('"');
			if (a == std::string::npos || b <= a)
				continue;
			std::string v = l.substr(a + 1, b - a - 1), name = l.substr(0, l.find_first_of(" ="));
			if (name == kind + "_directory") own = v;
			else if (name == kind + "s_in_content_dir") beside = v == "true";
			else if (name == "sort_" + kind + "s_enable" || name == "sort_" + kind + "s_by_content_enable") sorted |= v == "true";
		}
		if (!beside && !own.empty() && own != "default")
			dir = own[0] == '~' ? fs::getHomePath() + own.substr(1) : own;
		if (!sorted)
			return dir;
		std::vector<std::string> ends = { ".srm", ".sav" };
		if (kind == "savestate")
		{
			ends = { ".state", ".state.auto" };
			for (int i = 1; i < 10; i++) ends.push_back(".state" + std::to_string(i));
		}
		std::string best = dir;
		time_t last = 0;
		if (DIR* d = opendir(dir.c_str()))
		{
			while (dirent* e = readdir(d))
			{
				if (e->d_name[0] == '.' || (e->d_type != DT_DIR && e->d_type != DT_UNKNOWN && e->d_type != DT_LNK))
					continue;
				struct stat st;
				for (auto& end : ends)
					if (!stat((dir + "/" + e->d_name + "/" + stem + end).c_str(), &st) && st.st_mtime > last)
					{
						last = st.st_mtime;
						best = dir + "/" + e->d_name;
					}
			}
			closedir(d);
		}
		return best;
	}

	bool savesByItself(const Game* g)
	{
		std::ifstream cfg(raConfig(g));
		int n = 0;
		for (std::string l; std::getline(cfg, l);)
			n += !l.compare(0, 28, "savestate_auto_save = \"true\"") || !l.compare(0, 28, "savestate_auto_load = \"true\"");
		return n == 2;
	}

	std::vector<Save> saves(const Game* g)
	{
		std::vector<Save> out;
		if (!retroarch(g))
			return out;
		std::string stem = fs::getStem(g->path()), dir = saveFolder(g, "savestate");
		auto add = [&](const std::string& end, int slot) {
			struct stat st;
			std::string f = dir + "/" + stem + ".state" + end;
			if (stat(f.c_str(), &st) || !st.st_size)
				return;
			Save s;
			s.file = f;
			s.slot = slot;
			s.time = (long long)st.st_mtime;
			s.when = ago(s.time);
			if (!access((f + ".png").c_str(), R_OK))
				s.picture = f + ".png";
			out.push_back(s);
		};
		// "Start over" puts it aside while the game runs; the console may have been switched off right then
		std::string automatic = dir + "/" + stem + ".state.auto";
		if (access(automatic.c_str(), F_OK) && !access((automatic + ".wait").c_str(), F_OK))
			if (rename((automatic + ".wait").c_str(), automatic.c_str())) {}
		add(".auto", -1);
		add("", 0);
		for (int i = 1; i < 100; i++)
			add(std::to_string(i), i);
		std::stable_sort(out.begin(), out.end(), [](const Save& a, const Save& b) { return a.time > b.time; });
		return out;
	}

	// The game's own save (battery, memory card): its file, what is in it, and when it was written
	static std::string ownSave(const Game* g, long long& when)
	{
		std::string stem = saveFolder(g, "savefile") + "/" + fs::getStem(g->path());
		struct stat st;
		for (const char* e : { ".srm", ".sav" })
			if (!stat((stem + e).c_str(), &st) && st.st_size && st.st_size < 32 << 20)
			{
				unsigned long long h = 1469598103934665603ULL;
				std::ifstream f(stem + e, std::ios::binary);
				char part[16384];
				while (f.read(part, sizeof part), f.gcount() > 0)
					for (int i = 0; i < f.gcount(); i++) h = (h ^ (unsigned char)part[i]) * 1099511628211ULL;
				when = (long long)st.st_mtime;
				return std::to_string(h);
			}
		return "";
	}

	// RetroArch writes that file each time a game is closed, so its date alone says nothing: only a new content does
	void rememberOwn(const Game* g)
	{
		long long when = 0;
		std::string is = retroarch(g) ? ownSave(g, when) : "", was = Conf::get("own:" + g->path());
		if (!is.empty() && was.compare(0, is.size() + 1, is + " "))
			Conf::set("own:" + g->path(), is + " " + std::to_string(when));
	}

	long long savedLater(const Game* g, long long time)
	{
		long long when = 0;
		std::string is = ownSave(g, when), was = Conf::get("own:" + g->path());
		if (is.empty())
			return 0;
		if (!was.compare(0, is.size() + 1, is + " "))
			when = atoll(was.c_str() + is.size() + 1);
		return when > time + 90 ? when : 0;
	}

	std::string ago(long long t)
	{
		time_t now = time(nullptr), then = (time_t)t;
		struct tm a, b;
		localtime_r(&now, &a);
		localtime_r(&then, &b);
		char s[40];
		strftime(s, sizeof s, Settings::getInstance()->getBool("ClockMode12") ? "%I:%M %p" : "%H:%M", &b);
		if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday)
			return std::string("Today, ") + (s[0] == '0' && strchr(s, 'M') ? s + 1 : s);
		time_t before = now - 86400;
		localtime_r(&before, &a);
		if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday)
			return std::string("Yesterday, ") + (s[0] == '0' && strchr(s, 'M') ? s + 1 : s);
		localtime_r(&now, &a);
		strftime(s, sizeof s, a.tm_year == b.tm_year ? "%e %B" : "%e %B %Y", &b);
		return s[0] == ' ' ? s + 1 : s;
	}

	std::string ago(const std::string& w)
	{
		struct tm m;
		memset(&m, 0, sizeof m);
		if (w.size() < 15 || !strptime(w.c_str(), "%Y%m%dT%H%M%S", &m))
			return "";
		m.tm_isdst = -1;
		std::string s = ago((long long)mktime(&m));
		return s.substr(0, s.find(','));
	}

	std::string about(Game* g)
	{
		for (auto f : g->versions)
			if (!f->getMetadata("desc").empty())
				return f->getMetadata("desc");
		return "";
	}

	std::string video(Game* g)
	{
		for (auto f : g->versions)
		{
			std::string v = f->getVideoPath();
			if (!v.empty() && fs::exists(v))
				return v;
		}
		return "";
	}

	// --- pictures ---------------------------------------------------------------------------------------------------

	using Paint::Pixels;

	struct Files { std::string id, image, thumb, logo, chosen; };

	static bool there(const std::string& p) { return !p.empty() && !access(p.c_str(), R_OK); }

	static Files files(Game* g)
	{
		Files o;
		o.id = g->console->id;
		o.chosen = Conf::get("picture:" + g->path());
		std::vector<FileData*> order(1, g->file);
		for (auto f : g->versions)
			if (f != g->file)
				order.push_back(f);
		for (auto f : order)
		{
			std::string image = f->getImagePath(), thumb = f->getThumbnailPath(), logo = f->getMarqueePath();
			if (o.image.empty() && there(image)) o.image = image;
			if (o.thumb.empty() && thumb != image && there(thumb)) o.thumb = thumb;
			if (o.logo.empty() && there(logo)) o.logo = logo;
			if (!o.image.empty())
				break;
		}
		if (o.id == "ports")
		{
			// PortMaster keeps better pictures with the port itself; the script says which folder it is
			std::ifstream f(g->path());
			std::string l, dir;
			for (int i = 0; i < 60 && std::getline(f, l) && dir.empty(); i++)
			{
				size_t a = l.find("GAMEDIR=");
				if (a == std::string::npos) continue;
				size_t b = l.find("/ports/", a);
				if (b == std::string::npos) continue;
				dir = l.substr(b + 7);
				dir = dir.substr(0, dir.find_first_of("\"'/ $"));
			}
			if (!dir.empty())
				for (const char* n : { "screenshot.png", "screenshot.jpg" })
				{
					std::string p = fs::getParent(g->path()) + "/" + dir + "/" + n;
					if (there(p)) { o.image = p; break; }
				}
		}
		return o;
	}

	// Many game lists have one picture with everything in it: the screenshot above, the box in front of it at the bottom,
	// on a rounded dark card. These find the two again.
	static bool isCard(const Pixels& p)
	{
		return p && p.h > p.w * 1.25f && p.w >= 120 && p.at(0, 0)[3] < 40 && p.at(p.w - 1, 0)[3] < 40 && p.at(p.w - 1, p.h - 1)[3] < 40 && p.at(p.w / 2, p.h / 2)[3] > 200;
	}

	static float away(const unsigned char* a, const unsigned char* b)
	{
		return (float)(std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]));
	}

	static Pixels boxOf(const Pixels& p)
	{
		float k = p.w / 250.f;
		int bottom = (int)(340 * k), low = (int)(327 * k), left = (int)(17 * k), mid = p.w / 2;
		if (bottom >= p.h)
			return Pixels();
		// below the screenshot the card is plain: the box begins where the colour stops being the card's
		int half = 0;
		for (int side = -1; side <= 1; side += 2)
			for (int d = mid - left; d > (int)(30 * k); d--)
			{
				int n = 0;
				for (int y = low; y < bottom - 2; y++)
					n += away(p.at(mid + side * d, y), p.at(side < 0 ? left - 1 : p.w - left, y)) > 36;
				if (n > (bottom - 2 - low) / 2) { half = std::max(half, d); break; }
			}
		if (half < (int)(40 * k))
			half = (int)(65 * k); // a box as dark as the card
		// its upper edge: the line where the most colours change at once
		int top = 0;
		float best = 0;
		for (int y = (int)(150 * k); y < (int)(265 * k); y++)
		{
			int n = 0;
			for (int x = mid - half + 2; x < mid + half - 2; x++)
				n += away(p.at(x, y), p.at(x, y - 1)) > 42;
			float v = (float)n * (std::abs(y - (int)(161 * k)) <= 1 ? 1.5f : 1); // where it nearly always is
			if (v > best) { best = v; top = y; }
		}
		if (best < half * .7f)
			top = (int)(161 * k);
		return Paint::part(p, (float)(mid - half), (float)top, (float)half * 2, (float)(bottom - top), half * 2, bottom - top);
	}

	static Pixels shotOf(const Pixels& p)
	{
		float k = p.w / 250.f;
		return Paint::trimmed(Paint::part(p, 17 * k, 14 * k, 216 * k, 145 * k, (int)(216 * k), (int)(145 * k)));
	}

	// the strip with the console's name on the left of a box says nothing here
	static Pixels withoutStrip(const Pixels& p, const std::string& id)
	{
		float r = (float)p.w / p.h, cut = 0;
		if (id == "psx" && r > 1.08f && r < 1.25f)
		{
			long sum = 0;
			int n = 0;
			for (int y = 0; y < p.h; y += 3)
				for (int x = (int)(p.w * .1f); x < (int)(p.w * .125f); x++, n++) // plain black between the logo and the name
					sum += p.at(x, y)[0] + p.at(x, y)[1] + p.at(x, y)[2];
			if (n && sum / n < 24) cut = .255f;
		}
		else if (r > .9f && r < 1.15f && id == "gba") cut = .22f;
		else if (r > .9f && r < 1.15f && (id == "gb" || id == "GB" || id == "gbc" || id == "GBC")) cut = .205f;
		else if (r > 1.f && r < 1.25f && id == "nds") cut = .13f;
		return cut > 0 ? Paint::part(p, p.w * cut, 0, p.w * (1 - cut), (float)p.h, (int)(p.w * (1 - cut)), p.h) : p;
	}

	static Pixels coverFrom(const Files& f)
	{
		if (!f.chosen.empty())
		{
			bool crop = f.chosen.compare(0, 5, "shot:") == 0;
			Pixels p = Paint::load(crop ? f.chosen.substr(5) : f.chosen);
			if (p)
				return crop ? (isCard(p) ? shotOf(p) : Paint::trimmed(p)) : isCard(p) ? withoutStrip(boxOf(p), f.id) : withoutStrip(p, f.id);
		}
		if (!f.thumb.empty())
		{
			Pixels p = Paint::load(f.thumb);
			if (isCard(p)) p = boxOf(p);
			if (p) return withoutStrip(p, f.id);
		}
		Pixels p = f.image.empty() ? Pixels() : Paint::load(f.image);
		if (isCard(p))
			return withoutStrip(boxOf(p), f.id);
		p = Paint::trimmed(p);
		p.plain = true; // a screenshot: the name goes on it
		return p;
	}

	static Pixels shotFrom(const Files& f)
	{
		Pixels p = f.image.empty() ? Pixels() : Paint::load(f.image);
		if (isCard(p))
			p = shotOf(p);
		if (!p && !f.thumb.empty())
			p = Paint::load(f.thumb);
		return Paint::trimmed(p);
	}

	static Pixels logoFrom(const Files& f, int w, int h)
	{
		Pixels p = f.logo.empty() ? Pixels() : Paint::load(f.logo);
		if (!p)
			return p;
		int l = p.w, t = p.h, r = -1, b = -1;
		for (int y = 0; y < p.h; y++)
			for (int x = 0; x < p.w; x++)
				if (p.at(x, y)[3] > 24) { l = std::min(l, x); r = std::max(r, x); t = std::min(t, y); b = std::max(b, y); }
		if (r <= l || b <= t)
			return Pixels();
		int pad = std::max(2, h / 12); // room for its shadow
		float k = std::min((float)(w - 2 * pad) / (r - l + 1), (float)(h - 2 * pad) / (b - t + 1));
		Pixels s = Paint::part(p, (float)l, (float)t, (float)(r - l + 1), (float)(b - t + 1), std::max(1, (int)((r - l + 1) * k)), std::max(1, (int)((b - t + 1) * k)));
		Pixels o;
		o.w = s.w + 2 * pad;
		o.h = s.h + 2 * pad;
		o.px.assign((size_t)(o.w * o.h) * 4, 0);
		for (int y = 0; y < s.h; y++)
			for (int x = 0; x < s.w; x++)
				o.at(x + pad, y + pad)[3] = s.at(x, y)[3];
		Paint::blur(o, std::max(1, pad / 3));
		for (size_t i = 3; i < o.px.size(); i += 4)
			o.px[i] = (unsigned char)(o.px[i] * .75f);
		// colours are mixed by hand here, the shadow is see-through itself
		for (int y = 0; y < s.h; y++)
			for (int x = 0; x < s.w; x++)
			{
				const unsigned char* c = s.at(x, y);
				unsigned char* d = o.at(x + pad, y + pad);
				float a = c[3] / 255.f, u = d[3] / 255.f * (1 - a), n = a + u;
				for (int q = 0; q < 3; q++)
					d[q] = n > 0 ? (unsigned char)(c[q] * a / n) : 0;
				d[3] = (unsigned char)(n * 255);
			}
		return o;
	}

	static std::string name(const char* what, const std::string& path, float w, float h)
	{
		return std::string(what) + ":" + path + "|" + std::to_string((int)w) + "x" + std::to_string((int)h);
	}

	Paint::Picture* cover(Game* g, float w, float h)
	{
		int W = (int)(w * Paint::scale()), H = (int)(h * Paint::scale());
		float r = 6 * Paint::scale();
		return Paint::picture(name("game", g->path() + "|cover", w, h), [=]() -> Paint::Make { Files f = files(g); return [=] {
			Pixels p = coverFrom(f);
			bool plain = p.plain;
			p = Paint::fill(p, W, H);
			p.plain = plain || !p;
			if (p && plain) // darker below, for the name
				for (int y = H / 3; y < H; y++)
				{
					float a = std::min(.85f, (y - H / 3.f) / (H * .6f));
					for (int x = 0; x < W; x++)
						for (int n = 0; n < 3; n++)
							p.at(x, y)[n] = (unsigned char)(p.at(x, y)[n] * (1 - a) + 12 * a);
				}
			Paint::corners(p, r);
			return p;
		}; });
	}

	Paint::Picture* wide(Game* g, float w, float h)
	{
		int W = (int)(w * Paint::scale()), H = (int)(h * Paint::scale());
		float r = 6 * Paint::scale();
		return Paint::picture(name("game", g->path() + "|wide", w, h), [=]() -> Paint::Make { Files f = files(g); return [=] {
			Pixels p = Paint::fill(shotFrom(f), W, H), l = logoFrom(f, (int)(W * .72f), (int)(H * .62f));
			if (!p)
			{
				p.plain = true;
				return p;
			}
			Paint::darken(p, l ? .3f : .18f);
			if (l)
				Paint::over(p, l, (W - l.w) / 2, (H - l.h) / 2);
			Paint::corners(p, r);
			return p;
		}; });
	}

	Paint::Picture* logo(Game* g, float w, float h)
	{
		int W = (int)(w * Paint::scale()), H = (int)(h * Paint::scale());
		return Paint::picture(name("game", g->path() + "|logo", w, h), [=]() -> Paint::Make { Files f = files(g); return [=] { return logoFrom(f, W, H); }; });
	}

	Paint::Picture* shot(Game* g, float w, float h)
	{
		int W = (int)(w * Paint::scale()), H = (int)(h * Paint::scale());
		return Paint::picture(name("game", g->path() + "|shot", w, h), [=]() -> Paint::Make { Files f = files(g); return [=] { return Paint::fill(shotFrom(f), W, H); }; });
	}

	Paint::Picture* behind(Game* g)
	{
		return Paint::picture(name("game", g->path() + "|behind", 0, 0), [=]() -> Paint::Make { Files f = files(g); return [=] {
			Pixels p = Paint::fill(shotFrom(f), 40, 30);
			Paint::blur(p, 3);
			p = Paint::part(p, 0, 0, (float)p.w, (float)p.h, 160, 120);
			Paint::blur(p, 3);
			return p;
		}; });
	}

	Paint::Picture* banner(Console* c, float w, float h)
	{
		// the game of this console that was played last, or the first one with a picture
		int W = (int)(w * Paint::scale()), H = (int)(h * Paint::scale());
		float r = 6 * Paint::scale();
		return Paint::picture(name("console", c->id, w, h), [=]() -> Paint::Make {
		List l = c->games;
		std::stable_sort(l.begin(), l.end(), [](const Game* a, const Game* b) { return a->played > b->played; });
		if (l.size() > 12)
			l.resize(12);
		std::vector<Files> all;
		for (auto g : l)
			all.push_back(files(g));
		return [=] {
			Pixels p;
			for (auto& f : all)
			{
				p = shotFrom(f);
				if (!p)
					continue;
				long sum = 0; // a nearly black screenshot makes a dull tile
				for (size_t i = 0; i + 3 < p.px.size(); i += 4 * 53)
					sum += p.px[i] + p.px[i + 1] + p.px[i + 2];
				if (sum / (long)(p.px.size() / (4 * 53) + 1) > 130)
					break;
			}
			p = Paint::fill(p, W, H);
			for (int y = 0; y < p.h; y++)
				for (int x = 0; x < p.w; x++)
				{
					float a = .84f - .62f * x / p.w;
					const int to[3] = { 11, 14, 19 };
					for (int n = 0; n < 3; n++)
						p.at(x, y)[n] = (unsigned char)(p.at(x, y)[n] * (1 - a) + to[n] * a);
				}
			Paint::corners(p, r);
			return p;
		}; });
	}

	Paint::Picture* file(const std::string& path, float w, float h, float corner)
	{
		int W = (int)(w * Paint::scale()), H = (int)(h * Paint::scale());
		float r = corner * Paint::scale();
		return Paint::picture(name("file", path, w, h), [=]() -> Paint::Make { return [=] {
			bool crop = path.compare(0, 5, "shot:") == 0;
			Pixels p = Paint::load(crop ? path.substr(5) : path);
			p = Paint::fill(crop ? (isCard(p) ? shotOf(p) : Paint::trimmed(p)) : isCard(p) ? boxOf(p) : p, W, H);
			if (r > 0)
				Paint::corners(p, r);
			return p;
		}; });
	}

	std::vector<std::pair<std::string, std::string>> choices(Game* g)
	{
		std::vector<std::pair<std::string, std::string>> o;
		std::set<std::string> had;
		auto add = [&](const std::string& n, const std::string& p, bool shot) {
			if (there(p) && had.insert((shot ? "s" : "b") + p).second)
				o.push_back(std::make_pair(n, (shot ? "shot:" : "") + p));
		};
		for (auto f : g->versions)
		{
			add("Box", f->getThumbnailPath(), false);
			if (f->getThumbnailPath().empty() || f->getThumbnailPath() == f->getImagePath())
				add("Box", f->getImagePath(), false);
			add("Screenshot", f->getImagePath(), true);
		}
		for (auto& s : saves(g))
			add("Save, " + s.when, s.picture, true);
		// screenshots taken in the game: "Name-261224-001500.png"
		std::string stem = fs::getStem(g->path());
		std::vector<std::string> own;
		for (auto& d : { fs::getHomePath() + "/.config/retroarch/screenshots", std::string("/roms/screenshots"), std::string("/roms2/screenshots"), fs::getParent(g->path()) })
			if (DIR* q = opendir(d.c_str()))
			{
				while (dirent* e = readdir(q))
				{
					std::string n = e->d_name;
					if (n.size() > stem.size() + 5 && !n.compare(0, stem.size() + 1, stem + "-") && n.substr(n.size() - 4) == ".png" && isdigit((unsigned char)n[stem.size() + 1]))
						own.push_back(d + "/" + n);
				}
				closedir(q);
			}
		std::sort(own.rbegin(), own.rend());
		if (own.size() > 20)
			own.resize(20);
		for (auto& p : own)
			add("Your screenshot", p, true);
		return o;
	}

	void choose(Game* g, const std::string& picture)
	{
		Conf::set("picture:" + g->path(), picture);
		Paint::drop("game:" + g->path() + "|");
	}
}
