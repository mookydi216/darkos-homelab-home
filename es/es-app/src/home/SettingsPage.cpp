#include "home/Rows.h"
#include "home/Pc.h"

#include "ApiSystem.h"
#include "AudioManager.h"
#include "CollectionSystemManager.h"
#include "guis/GuiCollectionSystemsOptions.h"
#include "guis/GuiGeneralScreensaverOptions.h"
#include "guis/GuiMenu.h"
#include "guis/GuiSlideshowScreensaverOptions.h"
#include "guis/GuiVideoScreensaverOptions.h"
#include "guis/GuiMetaDataEd.h"
#include "guis/GuiGameScraper.h"
#include "guis/GuiDetectDevice.h"
#include "guis/GuiInputConfig.h"
#include "guis/GuiMsgBox.h"
#include "guis/GuiInfoPopup.h"
#include "guis/GuiTextEditPopup.h"
#include "InputManager.h"
#include "scrapers/Scraper.h"
#include "guis/GuiTools.h"
#include "InputConfig.h"
#include "Log.h"
#include "platform.h"
#include "PowerSaver.h"
#include "resources/ResourceManager.h"
#include "resources/TextureData.h"
#include "Scripting.h"
#include "Settings.h"
#include "SystemConf.h"
#include "SystemData.h"
#include "ThemeData.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "views/UIModeController.h"
#include "views/ViewController.h"
#include "VolumeControl.h"
#include "Window.h"

#include "guis/GuiTextEditPopupKeyboard.h"
#include <rapidjson/document.h>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unistd.h>

using namespace Paint;
typedef std::vector<std::string> Names;

bool SettingsPage::sReload = false;

// --- small helpers --------------------------------------------------------------------------------------------------

static Settings* S() { return Settings::getInstance(); }
static bool on(const char* k) { return S()->getBool(k); }
static std::string str(const char* k) { return S()->getString(k); }
static void put(const char* k, bool v) { S()->setBool(k, v); S()->saveFile(); }
static void put(const char* k, const std::string& v) { S()->setString(k, v); S()->saveFile(); }
static void putInt(const char* k, int v) { S()->setInt(k, v); S()->saveFile(); }
static void sh(const std::string& c) { if (system((c + " >/dev/null 2>&1").c_str())) LOG(LogWarning) << "did not work: " << c; }
static const char* FETCHED = "/dev/shm/homelab-home.startup"; // how looking for new startup pictures went
static bool there(const std::string& p) { return !access(p.c_str(), F_OK); }
static std::string home() { return Utils::FileSystem::getHomePath(); }

static int index(const Names& l, const std::string& v, int otherwise = 0)
{
	auto it = std::find(l.begin(), l.end(), v);
	return it == l.end() ? otherwise : (int)(it - l.begin());
}

// a switch that is nothing but one of the menu's own settings
static Setting flag(const std::string& label, const char* key, const std::string& note = "", bool upsideDown = false)
{
	return Setting::toggle(label, on(key) != upsideDown, [key, upsideDown](int v) { put(key, (v != 0) != upsideDown); }, note);
}

static Setting own(const std::string& label, const char* key, bool otherwise, const std::string& note = "")
{
	return Setting::toggle(label, Conf::on(key, otherwise), [key](int v) { Conf::set(key, v ? "1" : "0"); if (HomeView::get()) HomeView::get()->refresh(); }, note);
}

// one of several values; "names" is what is shown, "values" what is kept
static Setting pick(const std::string& label, const char* key, const Names& names, const Names& values, const std::function<void(const std::string&)>& after = nullptr, const std::string& note = "")
{
	return Setting::choice(label, names, index(values, str(key)), [key, values, after](int i) {
		put(key, values[i]);
		if (after) after(values[i]);
	}, note);
}

// files in ~/.config that dArkOS's own scripts look for
static void marker(const std::string& all, const std::string& now)
{
	std::string d = home() + "/.config/";
	sh("rm -f " + d + all);
	if (!now.empty())
		sh("touch " + d + now);
}

static std::string panelValue(const std::string& key)
{
	std::ifstream f(home() + "/.config/quickpanel/conf");
	for (std::string l; std::getline(f, l);)
		if (l.compare(0, key.size() + 1, key + "=") == 0)
			return l.substr(key.size() + 1);
	return "";
}

static std::string retro()
{
	for (auto& d : { std::string("/roms/homelab-retro"), std::string("/roms2/homelab-retro"), home() + "/homelab-retro" })
		if (there(d + "/retro-sync-client.py"))
			return d;
	return "";
}

static void confirm(Window* w, const std::string& what, const std::string& yes, const std::function<void()>& f)
{
	std::vector<Sheet::Item> i;
	i.push_back(Sheet::Item(yes, f));
	i.push_back(Sheet::Item("Cancel", nullptr));
	w->pushGui(new Sheet(w, what, i));
}

// one of the console's own Options, on its own text screen, as the classic menu starts them
static void runTool(Window* w, const std::string& script)
{
	AudioManager::getInstance()->deinit();
	VolumeControl::getInstance()->deinit();
	w->deinit(true);
	sh("sudo -n chmod 666 /dev/tty1");
	std::string p = Utils::String::replace(script, "'", "'\\''");
	if (system(("/bin/bash '" + p + "' 2>&1 > /dev/tty1").c_str())) {}
	if (system("setterm -clear all > /dev/tty1")) {}
	w->init(true);
	VolumeControl::getInstance()->init();
	AudioManager::getInstance()->init();
	w->normalizeNextUpdate();
	if (HomeView::get())
		HomeView::get()->refresh();
}

static void toClassic(Window* w, const std::string& why)
{
	confirm(w, why + " To come back: Options, Homelab Home.", "Go there", [] {
		std::string boot; // only until the console is switched off: it always starts with this menu
		std::getline(std::ifstream("/proc/sys/kernel/random/boot_id") >> std::ws, boot);
		std::ofstream(Conf::folder() + "/classic") << boot << "\n";
		quitES(QuitMode::RESTART);
	});
}

// The classic menu's own windows for the things that are used once: they do their work as before
static GuiMenu* classic(Window* w)
{
	static std::unique_ptr<GuiMenu> m;
	m.reset(new GuiMenu(w, false));
	return m.get();
}

// --- the page -------------------------------------------------------------------------------------------------------

SettingsPage::SettingsPage(Window* w, const std::string& at) : Page(w), mAt(0), mInside(false), mFetch(0), mRows(w)
{
	sReload = false;
	groups();
	for (int i = 0; i < (int)mGroups.size(); i++)
		if (mGroups[i].name == at) { mAt = i; mInside = true; }
	mGroups[mAt].open();
}

SettingsPage::~SettingsPage()
{
	S()->saveFile();
	bool again = sReload;
	sReload = false;
	mWindow->postToUiThread([again](Window*) {
		if (HomeView* h = HomeView::get()) { if (again) h->reload(); else h->refresh(); }
	});
}

void HomeView::settings(Window* w, const std::string& at) { w->pushGui(new SettingsPage(w, at)); }

void SettingsPage::groups()
{
	auto panel = [this](const std::string& page, const std::string& name, const char* word) {
		return [this, page, name, word] {
			if (Panel::there())
				mRows.openPanel(page, name);
			else
				mRows.open(name, [this, name, word] { // without the quick panel: the console's own Options
					Settings_ r;
					for (auto& f : Utils::FileSystem::getDirContent("/opt/system"))
					{
						std::string n = Utils::FileSystem::getStem(f), l = Utils::String::replace(Utils::String::toLower(n), "-", "");
						if (l.find(word) != std::string::npos && l.size() > 3)
							r.push_back(Setting::action(n, [this, f] { runTool(mWindow, f); }));
					}
					if (r.empty())
						r.push_back(Setting::info(name + " is set up in the console's Options", "", "System, Options and tools"));
					return r;
				});
		};
	};
	mGroups.push_back({ "Display", [this] { display(); } });
	mGroups.push_back({ "Sound", [this] { sound(); } });
	mGroups.push_back({ "Wi-Fi", panel("quick/wifi", "Wi-Fi", "wifi") });
	mGroups.push_back({ "Bluetooth", panel("quick/bt", "Bluetooth", "bluetooth") });
	mGroups.push_back({ "Library", [this] { library(); } });
	if (Panel::homelab() && Panel::there())
		mGroups.push_back({ "Homelab", panel("homelab", "Homelab", "homelab") });
	if (DownloadsPage::any())
		mGroups.push_back({ "Downloads", [this] {
			mRows.open("Downloads", [this] {
				Settings_ r;
				r.push_back(Setting::page("See the downloads", [this] { mWindow->pushGui(new DownloadsPage(mWindow)); }, "", "What is on its way, what waits and what is done"));
				r.push_back(Setting::toggle("Download card at the bottom", Page::downloadBarOn(), [](int v) { Page::downloadBarOn(v != 0); }));
				return r;
			});
		} });
	mGroups.push_back({ "Look", [this] { look(); } });
	mGroups.push_back({ "System", [this] { system(); } });
	if (Panel::there())
		mGroups.push_back({ "Updates", panel("set/update", "Updates", "update") });
}

void SettingsPage::display()
{
	mRows.open("Display", [this] {
		Settings_ r;
		r.push_back(Setting::slider("Brightness", ApiSystem::getInstance()->getBrightnessLevel(), [](int v) {
			v = std::max(1, v);
			ApiSystem::getInstance()->setBrighness(v);
			SystemConf::getInstance()->set("brightness.level", std::to_string(v));
		}));
		if (Panel::there())
			r.push_back(Setting::toggle("Night mode", panelValue("night") == "1", [](int v) {
				static auto alive = std::make_shared<int>(0);
				Panel::ask({ "set", "quick", "night", v ? "1" : "0" }, "", alive, [](const std::vector<std::string>&) {});
			}));
		const int minutes[] = { 0, 1, 2, 5, 10, 15, 30, 60 };
		Names names = { "Never", "1 minute", "2 minutes", "5 minutes", "10 minutes", "15 minutes", "30 minutes", "1 hour" };
		int now = S()->getInt("ScreenSaverTime") / 60000, at = 0;
		for (int i = 0; i < 8; i++)
			if (now >= minutes[i]) at = i;
		r.push_back(Setting::choice("Screen off when idle", names, at, [minutes](int i) {
			putInt("ScreenSaverTime", minutes[i] * 60000);
			PowerSaver::updateTimeouts();
		}));
		if (!retro().empty() && there("/boot/logo.bmp"))
		{
			std::string t = Utils::FileSystem::readAllText(retro() + "/retro-sync-state.json");
			size_t a = t.find("\"startup_mode\"");
			std::string m = a == std::string::npos ? "" : t.substr(a + 14, 16);
			r.push_back(Setting::page("Startup picture", [this] {
				if (mFetch != 1) // the ones added on the phone since the last sync
				{
					mFetch = 1;
					sh("rm -f " + std::string(FETCHED) + "; (python3 '" + retro() + "/retro-sync-client.py' startup sync >/dev/null 2>&1; echo $? > " + FETCHED + ") </dev/null &");
				}
				mRows.push("Startup picture", [this] {
					Settings_ q;
					std::string run = "python3 '" + retro() + "/retro-sync-client.py' startup ";
					auto ask = [this, run](const std::string& what) {
						return [this, run, what] {
							auto out = executeSystemScript(run + what + " 2>&1", nullptr);
							(void)out;
							Page::say(out.second ? "That did not work. Homelab Retro can tell you more" : "Shown from the next start");
							mRows.reload();
						};
					};
					std::string st = Utils::FileSystem::readAllText(retro() + "/retro-sync-state.json");
					auto value = [&st](const std::string& key) {
						size_t k = st.find("\"" + key + "\": \"");
						return k == std::string::npos ? std::string() : st.substr(k + key.size() + 5, st.find('"', k + key.size() + 5) - k - key.size() - 5);
					};
					std::string mode = value("startup_mode"), used = mode == "one" ? value("startup_pick") : "";
					q.push_back(Setting::action("The console's own", ask("original"), mode.empty() || mode == "original" ? "In use" : ""));
					q.push_back(Setting::action("Random, another one at every start", ask("random"), mode == "random" ? "In use" : ""));
					if (mFetch == 3)
						q.push_back(Setting::info("The Homelab did not answer", "", "New pictures come when the Wi-Fi is connected"));
					std::string l = Utils::FileSystem::readAllText(retro() + "/startup/list.json");
					// [{"id": "0123456789abcdef", "name": "Sea"}, …]
					for (size_t p = 0; (p = l.find("\"id\": \"", p)) != std::string::npos; p += 7)
					{
						std::string id = l.substr(p + 7, 16), file = retro() + "/startup/" + id + ".jpg";
						size_t n = l.find("\"name\": \"", p);
						std::string name = n == std::string::npos ? "Picture" : l.substr(n + 9, l.find('"', n + 9) - n - 9);
						if (id.find_first_not_of("0123456789abcdef") != std::string::npos || !there(file))
							continue;
						q.push_back(Setting::action(name, ask("use " + id), id == used ? "In use" : ""));
						q.back().picture = file;
					}
					if (mFetch == 1)
						q.push_back(Setting::info("Looking for new pictures…"));
					else
						q.push_back(Setting::info("Add pictures with the Homelab phone app", "", "Retro games, Handhelds, Startup pictures"));
					return q;
				});
			}, m.find("random") != std::string::npos ? "Random" : m.find("one") != std::string::npos ? "Yours" : "The console's own"));
		}
		r.push_back(own("Game picture behind the menu", "behind", true));
		r.push_back(own("Animations", "animations", true));
		r.push_back(Setting::page("More", [this] {
			mRows.push("More", [this] {
				Settings_ q;
				q.push_back(Setting::page("Screensaver", [this] { mWindow->pushGui(new GuiGeneralScreensaverOptions(mWindow, _("SCREENSAVER SETTINGS"))); }));
				q.push_back(flag("Show it when brightness changes", "BrightnessPopup"));
				q.push_back(flag("Pictures per second in the corner", "DrawFramerate", "For the menu itself. Games have it in the quick panel"));
				q.push_back(Setting::head("While a game loads"));
				q.push_back(pick("Show", "GameLoadingIMode", { "A picture", "Text drawing", "Moving picture", "A video", "Nothing" }, { "pic", "ascii", "gif", "vid", "none" }, [this](const std::string& v) {
					marker(".GameLoadingIMode*", ".GameLoadingIMode" + (v == "none" ? "NO" : Utils::String::toUpper(v)));
					mRows.reload();
				}));
				std::string mode = str("GameLoadingIMode");
				if (mode == "pic")
					q.push_back(pick("Which picture", "GameLoadingImage", { "The console's own", "Logo", "Screenshot", "Box" }, { "default", "marquee", "image", "thumb" }, [](const std::string& v) {
						marker(".LOADING_IMAGE*", v == "default" ? "" : ".LOADING_IMAGE_" + Utils::String::toUpper(v));
					}));
				if (mode == "pic" || mode == "gif" || mode == "vid")
				{
					Names d = { "1.5", "2", "2.5", "3", "3.5", "4", "4.5", "5" }, n;
					for (auto& x : d) n.push_back(x + " seconds");
					q.push_back(pick("For how long", "ImagedelayTime", n, d, [](const std::string& v) { sh("echo " + v + " > " + home() + "/.config/.IMAGEDELAYTIME"); }));
				}
				return q;
			});
		}));
		return r;
	});
}

void SettingsPage::sound()
{
	mRows.open("Sound", [this] {
		Settings_ r;
		r.push_back(Setting::slider("Volume", VolumeControl::getInstance()->getVolume(), [](int v) { VolumeControl::getInstance()->setVolume(v); }));
		if (Panel::there())
			r.push_back(Setting::page("Speaker, headphones, earbuds", [this] { mRows.pushPanel("quick", "Quick Settings"); }));
		r.push_back(Setting::toggle("Music in the menu", on("audio.bgmusic"), [](int v) {
			put("audio.bgmusic", v != 0);
			if (v) AudioManager::getInstance()->playRandomMusic();
			else AudioManager::getInstance()->stopMusic();
		}));
		if (Panel::there())
		{
			r.push_back(Setting::page("What plays there", [this] { mRows.pushPanel("p:30-music/front", "Menu music"); }));
			r.push_back(Setting::page("Music player", [this] { mRows.pushPanel("p:30-music", "Music"); }, "", "Playlists and songs, also while you play"));
		}
		r.push_back(flag("Sound in game videos", "VideoAudio"));
		r.push_back(Setting::toggle("Battery warning by voice", str("VerbalBatteryWarning") != "no", [](int v) {
			put("VerbalBatteryWarning", std::string(v ? "yes" : "no"));
			marker(".NOVERBALBATTERYWARNING", v ? "" : ".NOVERBALBATTERYWARNING");
		}));
		r.push_back(Setting::page("More", [this] {
			mRows.push("More", [this] {
				Settings_ q;
				q.push_back(flag("Show it when volume changes", "VolumePopup"));
				q.push_back(Setting::head("Music and sounds"));
				const Names sec = { "0", "1", "3", "5" };
				q.push_back(Setting::choice("Name of the song when it changes", { "Off", "1 second", "3 seconds", "5 seconds" }, index(sec, Conf::get("song", "3")), [sec](int i) { Conf::set("song", sec[i]); }));
				q.push_back(flag("Only music of the console you are in", "audio.persystem"));
				q.push_back(flag("Quieter while a video plays", "VideoLowersMusic"));
				q.push_back(flag("Sounds when moving", "EnableSounds", "In the classic menu"));
				q.push_back(flag("Music of the theme", "audio.thememusics", "In the classic menu"));
				q.push_back(Setting::head("Battery warning"));
				q.push_back(pick("Voice", "VerbalBatteryVoice", { "Man 1", "Man 2", "Woman" }, { "male1", "male2", "female" }, [](const std::string& v) {
					marker(".MBROLA_VOICE*", v == "male2" ? ".MBROLA_VOICE_MALE3" : v == "female" ? ".MBROLA_VOICE_FEMALE" : "");
				}));
				Names v = { "Default" }, n = { "The console's own" };
				for (int i = 5; i <= 50; i += 5) { v.push_back(std::to_string(i)); n.push_back(std::to_string(i) + "%"); }
				q.push_back(pick("Warn at", "VerbalBatteryThreshold", n, v, [](const std::string& x) {
					std::string f = home() + "/.config/.CUSTOM_BATT_LIFE_WARNING";
					sh(x == "Default" ? "rm -f " + f : "echo " + x + " > " + f);
				}));
				q.push_back(Setting::head("Sound card"));
				auto restart = [](const std::string&) { VolumeControl::getInstance()->deinit(); VolumeControl::getInstance()->init(); };
				Names c = { "default", "sysdefault", "dmix", "hw", "plughw", "null" }, d = { "PCM", "Speaker", "Master", "Digital", "Analogue" };
				for (auto p : { std::make_pair(&c, "AudioCard"), std::make_pair(&d, "AudioDevice") })
					if (!str(p.second).empty() && index(*p.first, str(p.second), -1) < 0)
						p.first->push_back(str(p.second));
				q.push_back(pick("Card", "AudioCard", c, c, restart));
				q.push_back(pick("Control", "AudioDevice", d, d, restart));
				if (there("/boot/rk3326-rg351mp-linux.dtb"))
					q.push_back(Setting::toggle("Swap the volume buttons", on("InvertVolBtns"), [](int x) {
						put("InvertVolBtns", x != 0);
						marker(".SWAPVOLUMEBUTTONS", x ? ".SWAPVOLUMEBUTTONS" : "");
					}));
				return q;
			});
		}));
		return r;
	});
}

void SettingsPage::library()
{
	mRows.open("Library", [this] {
		Settings_ r;
		r.push_back(Setting::toggle("One entry for each game", Conf::on("tidy", true), [](int v) { Conf::set("tidy", v ? "1" : "0"); sReload = true; }, "Versions and discs are on the game's page"));
		r.push_back(own("Continue from the last save", "continue", true, "Hold A to start from the beginning"));
		r.push_back(own("Video on a game's page", "video", true));
		r.push_back(own("Ideas for what to play", "smart", true, "Never played, long ago, short sessions"));
		const Names v = { "home", "library", "consoles", "game" };
		r.push_back(Setting::choice("Open at the start", { "Home", "Library", "Consoles", "The last game's page" }, index(v, Conf::get("start", "home")), [v](int i) { Conf::set("start", v[i]); }));
		r.push_back(Setting::page("Collections", [this] {
			mRows.push("Collections", [this] {
				Settings_ q;
				for (auto& c : Games::collections())
					q.push_back(Setting::action(c, [this, c] {
						confirm(mWindow, "Delete the collection " + c + "?", "Delete it, the games stay", [this, c] { Games::removeCollection(c); mRows.reload(); });
					}, std::to_string(Games::inCollection(c).size()) + " games"));
				if (q.empty())
					q.push_back(Setting::info("None yet", "", "Y on a game, then ··· and Collections"));
				q.push_back(Setting::page("Automatic collections", [this] { mWindow->pushGui(new GuiCollectionSystemsOptions(mWindow)); }, "", "The classic menu's own"));
				return q;
			});
		}, std::to_string(Games::collections().size())));
		if (!retro().empty())
			r.push_back(Setting::page("Get pictures and descriptions", [this] { pictures(); }, "", "From ScreenScraper and other sites"));
		else if (!getScraperList().empty())
			r.push_back(Setting::page("Get pictures and descriptions", [this] { classic(mWindow)->openScraperSettings(); }));
		r.push_back(Setting::page("More", [this] {
			mRows.push("More", [this] {
				Settings_ q;
				q.push_back(Setting::page("Consoles that show", [this] {
					mRows.push("Consoles that show", [] {
						Settings_ z;
						auto away = Utils::String::split(str("HiddenSystems"), ';');
						for (auto s : SystemData::sSystemVector)
						{
							if (s->isCollection() || s->isGroupChildSystem() || !s->isGameSystem())
								continue;
							std::string id = s->getName();
							z.push_back(Setting::toggle(s->getFullName(), std::find(away.begin(), away.end(), id) == away.end(), [id](int v) {
								auto l = Utils::String::split(str("HiddenSystems"), ';');
								l.erase(std::remove(l.begin(), l.end(), id), l.end());
								l.erase(std::remove(l.begin(), l.end(), std::string()), l.end());
								if (!v) l.push_back(id);
								put("HiddenSystems", Utils::String::join(l, ";"));
								sReload = true;
							}));
						}
						return z;
					});
				}));
				q.push_back(Setting::toggle("Hidden games too", on("ShowHiddenFiles"), [](int v) { put("ShowHiddenFiles", v != 0); sReload = true; }));
				q.push_back(Setting::action("Look for new games now", [this] {
					mWindow->postToUiThread([](Window* w) { GuiMenu::reloadAllGames(w, false); });
				}));
				q.push_back(Setting::head("How games are found"));
				q.push_back(flag("Look for new ports at the start", "ScanPorts"));
				q.push_back(flag("Pictures lying next to the games", "LocalArt", "Slower start"));
				q.push_back(flag("Only games that are in the lists", "ParseGamelistOnly", "Faster start, new files do not show"));
				q.push_back(flag("Write the lists when the menu closes", "SaveGamelistsOnExit"));
				q.push_back(Setting::action("Show every kind of file again", [this] {
					confirm(mWindow, "Show all kinds of files again?", "Yes, and read the games again", [this] {
						for (auto s : SystemData::sSystemVector) S()->setString(s->getName() + ".HiddenExt", "");
						S()->saveFile();
						mWindow->postToUiThread([](Window* w) { GuiMenu::reloadAllGames(w, false); });
					});
				}));
				return q;
			});
		}));
		return r;
	});
}

static Names languages()
{
	Names l = { "en" };
	std::string d = ResourceManager::getInstance()->getResourcePath(":/splash.svg");
	if (d.empty()) return l;
	d = Utils::FileSystem::getParent(d) + "/locale";
	for (auto& p : Utils::FileSystem::getDirContent(d))
		if (Utils::FileSystem::exists(p + "/emulationstation2.po") || Utils::FileSystem::exists(p + "/LC_MESSAGES/emulationstation2.po"))
			if (Utils::FileSystem::getFileName(p) != "en")
				l.push_back(Utils::FileSystem::getFileName(p));
	std::sort(l.begin() + 1, l.end());
	return l;
}

void SettingsPage::look()
{
	mRows.open("Look", [this] {
		Settings_ r;
		r.push_back(flag("12-hour clock", "ClockMode12"));
		r.push_back(Setting::toggle("Swap A and B in the menu", on("InvertButtons"), [](int v) { put("InvertButtons", v != 0); InputConfig::AssignActionButtons(); }));
		Names l = languages();
		if (l.size() > 1)
			r.push_back(pick("Language", "Language", l, l, nullptr, "For the classic windows"));
		r.push_back(Setting::page("Classic menu", [this] {
			mRows.push("Classic menu", [this] {
				Settings_ q;
				if (getenv("HOMELAB_HOME")) // set by the start script, which knows how to change over
					q.push_back(Setting::action("Go to the classic menu", [this] {
						toClassic(mWindow, "The classic menu opens. After the next start this one is back.");
					}));
				q.push_back(Setting::head("The settings below are for that menu"));
				auto sets = ThemeData::getThemeSets();
				Names t;
				for (auto& s : sets) t.push_back(s.first);
				if (!t.empty())
					q.push_back(pick("Theme", "ThemeSet", t, t, [](const std::string&) {
						// as the classic menu does: choices of the old theme would leave a blank screen
						for (auto k : { "ThemeRegionName", "ThemeColorSet", "ThemeIconSet", "ThemeMenu", "ThemeSystemView", "ThemeGamelistView", "GamelistViewStyle", "DefaultGridSize" })
							S()->setString(k, "");
						for (auto m : S()->getStringMap())
							if (Utils::String::startsWith(m.first, "subset.")) S()->setString(m.first, "");
						for (auto s : SystemData::sSystemVector) s->setSystemViewMode("automatic", Vector2f(0, 0));
						S()->saveFile();
					}));
				if (!t.empty())
					q.push_back(Setting::page("Parts of the theme", [this, t] {
						auto s = ViewController::get()->getState().getSystem();
						SystemData::sNoThemes = false; // only now: the home app itself needs none
						s->loadTheme();
						SystemData::sNoThemes = true;
						auto set = std::make_shared<OptionListComponent<std::string>>(mWindow, _("THEME"), false);
						for (auto& n : t) set->add(n, n, n == str("ThemeSet"));
						if (!set->hasSelection()) set->selectFirstItem();
						if (!str("ThemeSet").empty() && set->getSelected() == str("ThemeSet"))
							GuiMenu::openThemeConfiguration(mWindow, nullptr, set);
						else
							Page::say("Choose a theme first");
					}));
				q.push_back(Setting::page("What it shows", [this] {
					mRows.push("What it shows", [] {
						Settings_ z;
						z.push_back(flag("Clock", "DrawClock"));
						z.push_back(flag("Help at the bottom", "ShowHelpPrompts"));
						z.push_back(pick("Battery", "ShowBattery", { "No", "Icon", "Icon and number" }, { "", "icon", "text" }));
						z.push_back(flag("Network icon", "ShowNetworkIndicator"));
						z.push_back(flag("File names instead of titles", "ShowFilenames"));
						z.push_back(flag("Sort without The and A", "IgnoreLeadingArticles"));
						z.push_back(flag("Filters", "ForceDisableFilters", "", true));
						Names views = { "automatic", "basic", "detailed", "video", "grid" };
						z.push_back(pick("Lists look like", "GamelistViewStyle", { "Automatic", "Names", "Details", "Video", "Grid" }, views));
						return z;
					});
				}));
				q.push_back(Setting::page("How it moves", [this] {
					mRows.push("How it moves", [] {
						Settings_ z;
						z.push_back(pick("Between pages", "TransitionStyle", { "Automatic", "Fade", "Slide", "At once" }, { "auto", "fade", "slide", "instant" }, [](const std::string& v) { GuiComponent::ALLOWANIMATIONS = v != "instant"; }));
						z.push_back(pick("When a game starts", "GameTransitionStyle", { "Fade", "Slide", "At once" }, { "fade", "slide", "instant" }));
						z.push_back(flag("The row of consoles glides", "MoveCarousel"));
						z.push_back(flag("Left and right change the console", "QuickSystemSelect"));
						return z;
					});
				}));
				q.push_back(Setting::page("Where it starts", [this] {
					mRows.push("Where it starts", [] {
						Settings_ z;
						Names n = { "The first one" }, v = { "" };
						for (auto s : SystemData::sSystemVector)
							if (s->isVisible() && s->getName() != "retropie") { n.push_back(s->getFullName()); v.push_back(s->getName()); }
						z.push_back(pick("On the console", "StartupSystem", n, v));
						z.push_back(flag("In its list of games", "StartupOnGameList"));
						z.push_back(flag("Never show the row of consoles", "HideSystemView"));
						return z;
					});
				}));
				Names m = UIModeController::getInstance()->getUIModes();
				q.push_back(Setting::choice("Locked mode", m, index(m, str("UIMode")), [this, m](int i) {
					std::string v = m[i];
					if (v == "Full") { put("UIMode", v); return; }
					confirm(mWindow, "To unlock: " + UIModeController::getInstance()->getFormattedPassKeyStr(), "Lock the classic menu", [this, v] { put("UIMode", v); mRows.reload(); });
					mRows.reload();
				}, "The classic menu hides its settings"));
				return q;
			});
		}));
		return r;
	});
}

void SettingsPage::system()
{
	mRows.open("System", [this] {
		Settings_ r;
		if (there("/usr/local/bin/timezones"))
		{
			std::string now = SystemConf::getInstance()->get("system.timezone");
			if (now.empty()) now = Utils::String::trim(getShOutput("/usr/local/bin/timezones current"));
			r.push_back(Setting::page("Time zone", [this] {
				mRows.push("Time zone", [this] {
					Settings_ q;
					std::string l = getShOutput("/usr/local/bin/timezones available"), last;
					auto all = std::make_shared<Names>();
					std::stringstream s(l);
					for (std::string z; std::getline(s, z, ',');)
						if (!(z = Utils::String::trim(z)).empty()) all->push_back(z);
					std::vector<std::string> regions;
					for (auto& z : *all)
					{
						std::string g = z.substr(0, z.find('/'));
						if (std::find(regions.begin(), regions.end(), g) == regions.end()) regions.push_back(g);
					}
					auto set = [this](const std::string& z) {
						if (z.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/_+-") != std::string::npos) return;
						sh("sudo -n ln -sf /usr/share/zoneinfo/" + z + " /etc/localtime");
						SystemConf::getInstance()->set("system.timezone", z);
						tzset();
						Page::say(z);
					};
					for (auto& g : regions)
					{
						if (std::find(all->begin(), all->end(), g) != all->end()) { std::string z = g; q.push_back(Setting::action(g, [set, z] { set(z); })); continue; }
						q.push_back(Setting::page(g, [this, g, all, set] {
							mRows.push(g, [g, all, set] {
								Settings_ y;
								for (auto& z : *all)
									if (z.compare(0, g.size() + 1, g + "/") == 0)
										y.push_back(Setting::action(Utils::String::replace(z.substr(g.size() + 1), "_", " "), [set, z] { set(z); }));
								return y;
							});
						}));
					}
					return q;
				});
			}, now.substr(now.rfind('/') + 1)));
		}
		Names v = { "Off" }, n = { "Never" };
		for (int i = 5; i <= 60; i += 5) { v.push_back(std::to_string(i)); n.push_back(std::to_string(i) + " minutes"); }
		r.push_back(pick("Sleep when not used", "AutoSuspendTimeout", n, v, [](const std::string& x) {
			sh("echo " + x + " > " + home() + "/.config/.TIMEOUT");
			sh("/usr/local/bin/auto_suspend_update.sh");
		}));
		r.push_back(Setting::choice("Power button", { "Sleep", "Turn off" }, on("InvertPwrBtn"), [](int x) {
			put("InvertPwrBtn", x != 0);
			marker(".SWAPPOWERANDSUSPEND", x ? ".SWAPPOWERANDSUSPEND" : "");
		}));
		r.push_back(Setting::page("Options and tools", [this] {
			tools("/opt/system", "Options and tools");
		}));
		r.push_back(Setting::page("Emulators", [this] { classic(mWindow)->openEmulatorSettings(); }));
		r.push_back(Setting::page("Shut down or restart", [this] {
			mRows.push("Shut down or restart", [this] {
				Settings_ q;
				q.push_back(Setting::action("Shut down", [this] {
					confirm(mWindow, "Shut down?", "Shut down", [] { Scripting::fireEvent("quit", "shutdown"); Scripting::fireEvent("shutdown"); quitES(QuitMode::SHUTDOWN); });
				}));
				q.push_back(Setting::action("Restart", [this] {
					confirm(mWindow, "Restart the console?", "Restart", [] { Scripting::fireEvent("quit", "reboot"); Scripting::fireEvent("reboot"); quitES(QuitMode::REBOOT); });
				}));
				q.push_back(Setting::action("Restart only the menu", [] { Scripting::fireEvent("quit"); quitES(QuitMode::RESTART); }));
				if (on("ShowExit"))
					q.push_back(Setting::action("Close the menu", [this] { confirm(mWindow, "Close the menu?", "Close it", [] { Scripting::fireEvent("quit"); quitES(); }); }));
				return q;
			});
		}));
		r.push_back(Setting::page("More", [this] {
			mRows.push("More", [this] {
				Settings_ q;
				q.push_back(Setting::action("Set up the buttons again", [this] { classic(mWindow)->openConfigInput(); }));
				EmulatorData g;
				Names gov(g.mGovernors.begin(), g.mGovernors.end());
				q.push_back(Setting::choice("Processor in games", gov, index(gov, str("GlobalPerformanceGovernor"), index(gov, "performance")), [gov](int i) { put("GlobalPerformanceGovernor", gov[i]); }, "For games without a setting of their own"));
				q.push_back(pick("Menu saves power", "PowerSaverMode", { "No", "Normal", "More", "Most" }, { "disabled", "default", "enhanced", "instant" }, [](const std::string& v) {
					if (v == "instant") // the classic menu cannot move then
					{
						S()->setString("TransitionStyle", "instant");
						S()->setString("GameTransitionStyle", "instant");
						S()->setBool("MoveCarousel", false);
						S()->setBool("EnableSounds", false);
						S()->saveFile();
					}
					GuiComponent::ALLOWANIMATIONS = str("TransitionStyle") != "instant";
					PowerSaver::init();
				}));
				if (there("/etc/systemd/system/batteryplus.service") || there("/lib/systemd/system/batteryplus.service"))
					q.push_back(pick("Battery is read from", "BrMode", { "Voltage", "Power chip", "Native" }, { "Voltage", "PMIC", "Native" }, [](const std::string& v) {
						sh("echo " + v + " > " + home() + "/.config/.BRMODE; sudo -n systemctl restart batteryplus");
					}));
				if (there("/usr/local/bin/enable_zram"))
					q.push_back(Setting::toggle("Extra memory (zram, 1 GB)", on("EnableZram"), [](int v) {
						put("EnableZram", v != 0);
						if (v) sh("sudo -n grep -q enable_zram /var/spool/cron/crontabs/root || echo '@reboot /usr/local/bin/enable_zram &' | sudo -n tee -a /var/spool/cron/crontabs/root; /usr/local/bin/enable_zram &");
						else sh("sudo -n sed -i '/@reboot \\/usr\\/local\\/bin\\/enable_zram/d' /var/spool/cron/crontabs/root; sudo -n swapoff /dev/zram0; sudo -n zramctl --reset /dev/zram0 &");
					}));
				q.push_back(Setting::head("For looking into problems"));
				Names lv = { "default", "disabled", "warning", "error", "debug" };
				q.push_back(Setting::choice("Write down", { "The usual", "Nothing", "Warnings", "Errors", "Everything" }, index(lv, str("LogLevel")), [lv](int i) {
					put("LogLevel", i ? lv[i] : std::string());
					Log::setupReportingLevel();
					Log::init();
				}, "~/.emulationstation/es_log.txt"));
				q.push_back(Setting::head("Classic menu"));
				q.push_back(flag("Whole list when quitting", "ShowOnlyExit", "", true));
				q.push_back(flag("Load all pages at the start", "PreloadUI"));
				q.push_back(flag("Load pictures in the background", "ThreadedLoading"));
				q.push_back(Setting::toggle("Pictures in the size they show", on("OptimizeVRAM"), [](int v) { TextureData::OPTIMIZEVRAM = v != 0; put("OptimizeVRAM", v != 0); }));
				Names mb;
				for (int i = 40; i <= 1000; i += i < 200 ? 20 : 100) mb.push_back(std::to_string(i));
				int now = S()->getInt("MaxVRAM"), at = 0;
				for (int i = 0; i < (int)mb.size(); i++) if (atoi(mb[i].c_str()) <= now) at = i;
				Names mn;
				for (auto& x : mb) mn.push_back(x + " MB");
				q.push_back(Setting::choice("Memory for pictures", mn, at, [mb](int i) { putInt("MaxVRAM", atoi(mb[i].c_str())); }));
				q.push_back(Setting::head("This console"));
				std::string distro = Utils::String::trim(getShOutput("grep title /usr/share/plymouth/themes/text.plymouth 2>/dev/null | cut -c 7-50"));
				if (!distro.empty()) q.push_back(Setting::info("System", distro));
				q.push_back(Setting::info("Homelab Home", HOMELAB_HOME_VERSION));
				return q;
			});
		}));
		return r;
	});
}

// the scripts under Options, folders inside folders
void SettingsPage::tools(const std::string& folder, const std::string& title)
{
	mRows.push(title, [this, folder] {
		Settings_ q;
		std::vector<std::pair<std::string, std::string>> dirs, files;
		for (auto& f : Utils::FileSystem::getDirContent(folder))
		{
			std::string n = Utils::FileSystem::getFileName(f);
			if (Utils::FileSystem::isDirectory(f)) dirs.push_back({ n, f });
			else if (Utils::String::toLower(Utils::FileSystem::getExtension(n)) == ".sh") files.push_back({ Utils::FileSystem::getStem(f), f });
		}
		auto by = [](const std::pair<std::string, std::string>& a, const std::pair<std::string, std::string>& b) { return Utils::String::toLower(a.first) < Utils::String::toLower(b.first); };
		std::sort(dirs.begin(), dirs.end(), by);
		std::sort(files.begin(), files.end(), by);
		for (auto& d : dirs) q.push_back(Setting::page(d.first, [this, d] { tools(d.second, d.first); }));
		for (auto& f : files) q.push_back(Setting::action(f.first, [this, f] { runTool(mWindow, f.second); mRows.reload(); }));
		if (q.empty()) q.push_back(Setting::info("Nothing here"));
		return q;
	});
}

void SettingsPage::topWindow(bool top)
{
	Page::topWindow(top);
	if (top)
		mRows.reload();
}

void SettingsPage::press(Key k)
{
	if (!mInside)
	{
		int before = mAt, n = (int)mGroups.size();
		if (k == UP) mAt = (mAt + n - 1) % n;
		else if (k == DOWN) mAt = (mAt + 1) % n;
		else if (k == RIGHT || k == OK) mInside = true;
		else if (k == BACK) { close(); return; }
		if (k == L1 || k == L2) mAt = (mAt + n - 1) % n;
		if (k == R1 || k == R2) mAt = (mAt + 1) % n;
		if (mAt != before) mGroups[mAt].open();
		return;
	}
	if (k == L1 || k == L2 || k == R1 || k == R2)
	{
		int n = (int)mGroups.size();
		mAt = (mAt + (k == R1 || k == R2 ? 1 : n - 1)) % n;
		mGroups[mAt].open();
		return;
	}
	if (mRows.press(k))
		return;
	if (k == LEFT || k == BACK)
	{
		while (k == LEFT && mRows.back()) {}
		mInside = false;
	}
}

void SettingsPage::select() { close(); }

// The Homelab asks ScreenScraper and the other sites by name and keeps what it found; Homelab Retro writes it into the
// game lists. It goes on when this page is closed.
static const char* ART = "/dev/shm/homelab-art.json";

struct ArtJob { bool known = false, runs = false; int pid = 0, at = 0, of = 0, added = 0, none = 0; std::string system, why; };

static ArtJob artJob()
{
	ArtJob j;
	rapidjson::Document d;
	d.Parse(Utils::FileSystem::readAllText(ART).c_str());
	if (d.HasParseError() || !d.IsObject()) return j;
	auto n = [&](const char* k) { return d.HasMember(k) && d[k].IsInt() ? d[k].GetInt() : 0; };
	j.known = true;
	j.runs = n("pid") > 0 && there("/proc/" + std::to_string(n("pid")));
	j.pid = n("pid"); j.at = n("at"); j.of = n("of"); j.added = n("added"); j.none = n("none");
	if (d.HasMember("system") && d["system"].IsString()) j.system = d["system"].GetString();
	if (d.HasMember("why") && d["why"].IsString()) j.why = d["why"].GetString();
	return j;
}

static std::string quoted(const std::string& s) { return "'" + Utils::String::replace(s, "'", "'\\''") + "'"; }

void SettingsPage::pictures()
{
	mRows.push("Get pictures", [this] {
		Settings_ r;
		ArtJob j = artJob();
		mArt = j.runs;
		const Names src = { "screenscraper,thegamesdb", "screenscraper", "thegamesdb", "arcadedb", "zxinfo", "openretro", "homelab" };
		const Names srcName = { "All sites", "ScreenScraper", "TheGamesDB", "Arcade Database", "ZXInfo (Spectrum)", "OpenRetro (Amiga)", "Homelab covers" };
		std::string from = Conf::get("pic_from", src[0]);
		bool plain = from == "homelab", desc = Conf::on("pic_desc", true), video = Conf::on("pic_video", false), again = !plain && Conf::on("pic_again", false);
		auto start = [this, from, plain, desc, video, again](const std::string& system) {
			std::string c = plain ? "gamelist-art" : "scrape --sources " + from + " --picture " + (Conf::get("pic_kind", "cover") == "screenshot" ? "screenshot" : "cover")
				+ (desc ? " --desc" : "") + (Conf::on("pic_logo", true) ? " --logo" : "") + (video ? " --video" : "") + (again ? " --again" : "");
			sh("rm -f " + std::string(ART) + "; (python3 '" + retro() + "/retro-sync-client.py' " + c + (system.empty() ? "" : " --system " + quoted(system)) + " >/dev/null 2>&1) </dev/null &");
			mArt = true;
			mArtNext = 1500;
			sReload = true; // the lists are read again on the way out
			say("Looking for pictures. You can go on with something else.");
		};
		if (j.runs)
		{
			std::string name = j.system;
			for (auto s : SystemData::sSystemVector) if (s->getName() == j.system) name = s->getFullName();
			r.push_back(Setting::info("Looking" + (name.empty() ? "" : ": " + name), j.of ? std::to_string(j.at * 100 / j.of) + " %" : "",
				std::to_string(j.added) + " found, " + std::to_string(std::max(0, j.of - j.at)) + " to go" + (j.why.empty() ? "" : ". " + j.why)));
			r.push_back(Setting::action("Stop", [this, j] { kill(j.pid, SIGTERM); mArtNext = 700; mArt = true; }, "", "What was found stays"));
			return r;
		}
		if (j.known)
			r.push_back(Setting::info(j.added ? std::to_string(j.added) + (j.added == 1 ? " picture added" : " pictures added") : j.of ? "No new pictures" : "Nothing was missing", "",
				!j.why.empty() ? j.why : j.none ? "Not known there: " + std::to_string(j.none) : ""));
		std::vector<std::pair<SystemData*, int>> l;
		int all = 0;
		for (auto s : SystemData::sSystemVector)
		{
			if (s->isCollection() || !s->isGameSystem() || s->isGroupSystem() || s->getName() == "ports") continue;
			int n = 0;
			for (auto f : s->getRootFolder()->getFilesRecursive(GAME))
			{
				auto& m = f->getMetadata();
				if (again || m.get("image").empty() || (!plain && desc && m.get("desc").empty()) || (!plain && video && m.get("video").empty())) n++;
			}
			if (n) l.push_back({ s, n });
			all += n;
		}
		r.push_back(Setting::head("What"));
		r.push_back(Setting::choice("From", srcName, index(src, from), [this, src](int i) { Conf::set("pic_from", src[i]); mRows.reload(); }));
		if (!plain)
		{
			const Names k = { "cover", "screenshot" };
			r.push_back(Setting::choice("Picture", { "Box", "Screenshot" }, index(k, Conf::get("pic_kind", "cover")), [k](int i) { Conf::set("pic_kind", k[i]); }));
			auto sw = [this](const std::string& label, const char* key, bool otherwise, const std::string& note = "") {
				return Setting::toggle(label, Conf::on(key, otherwise), [this, key](int v) { Conf::set(key, v ? "1" : "0"); mRows.reload(); }, note);
			};
			r.push_back(sw("Descriptions", "pic_desc", true, "Also year, maker, kind and rating"));
			r.push_back(sw("Logos", "pic_logo", true));
			r.push_back(sw("Videos", "pic_video", false, "About 2 to 5 MB for each game"));
			r.push_back(sw("Replace what is there", "pic_again", false));
			r.push_back(Setting::action("ScreenScraper account", [this] {
				mWindow->pushGui(new GuiTextEditPopupKeyboard(mWindow, "ScreenScraper name", "", [this](const std::string& user) {
					if (Utils::String::trim(user).empty()) return;
					mWindow->pushGui(new GuiTextEditPopupKeyboard(mWindow, "ScreenScraper password", "", [this, user](const std::string& pw) {
						std::string f = "/dev/shm/homelab-home.login"; // not on a command line, where any program could read it
						unlink(f.c_str());
						int h = ::open(f.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
						if (h < 0) return;
						std::string t = pw + "\n";
						bool ok = write(h, t.data(), t.size()) == (ssize_t)t.size();
						::close(h);
						if (ok) sh("python3 '" + retro() + "/retro-sync-client.py' scrape-account --user " + quoted(Utils::String::trim(user)) + " < " + f + " >/dev/null 2>&1");
						unlink(f.c_str());
						say("Saved. It is used from the next search on.");
					}, false));
				}, false));
			}, "Optional", "Free at screenscraper.fr, makes it faster"));
		}
		r.push_back(Setting::head("Look for"));
		if (all)
			r.push_back(Setting::action("All consoles", [start] { start(""); }, std::to_string(all) + (all == 1 ? " game" : " games")));
		else
			r.push_back(Setting::info("Nothing is missing", "", ""));
		for (auto& p : l)
		{
			std::string id = p.first->getName();
			r.push_back(Setting::action(p.first->getFullName(), [start, id] { start(id); }, std::to_string(p.second)));
		}
		return r;
	});
}

void SettingsPage::update(int ms)
{
	mRows.update(ms);
	if (mArt && mRows.title() == "Get pictures" && (mArtNext -= ms) <= 0)
	{
		mArtNext = 1000;
		mRows.reload();
	}
	if (mFetch == 1 && there(FETCHED))
	{
		std::string code = Utils::FileSystem::readAllText(FETCHED);
		if (!code.empty())
		{
			mFetch = code[0] == '0' ? 2 : 3;
			if (mRows.title() == "Startup picture") mRows.reload();
		}
	}
	Page::update(ms);
}

void SettingsPage::render(const Transform4x4f&)
{
	rect(0, 0, W(), H(), INK);
	text(24, 25, "Settings", 19, WHITE);
	if (mRows.depth() > 1)
		text(24 + width("Settings", 19) + 12, 26, "›  " + mRows.title(), 14, MUTE, false, FROM, W() * .5f);
	status(W() - 20);
	for (int i = 0; i < (int)mGroups.size(); i++)
	{
		float step = std::min(45.f, (H() - 62 - 46) / mGroups.size()), y = 62 + i * step;
		if (i == mAt)
			round(14, y + (38 - (step - 5)) / 2 - (45 - step) / 2, 170, step - 5, 8, mInside ? 0x1C212AFF : FIELD);
		text(28, y + 19 - (45 - step) / 2, mGroups[i].name, 15, i == mAt ? WHITE : MUTE);
	}
	mRows.draw(212, 62, W() - 230, H() - 62 - 50, mInside);
	std::string ok = on("InvertButtons") ? "B" : "A", back = ok == "A" ? "B" : "A";
	std::vector<std::pair<std::string, std::string>> f;
	std::string what = mInside ? mRows.okText() : "Open";
	if (!what.empty()) f.push_back({ ok, what });
	f.push_back({ back, "Back" });
	footer(f, false);
	drawMessage();
}

#ifndef __aarch64__
// for the pictures of the test on a PC: opens one of the classic windows at once
void showClassicWindow(Window* w, const std::string& n)
{
	SystemData* sys = nullptr;
	for (auto s : SystemData::sSystemVector) if (!sys && s->isGameSystem() && !s->isCollection()) sys = s;
	FileData* f = sys ? sys->getRootFolder()->getFilesRecursive(GAME).front() : nullptr;
	ScraperSearchParams p; p.game = f; p.system = sys;
	if (n == "collections") w->pushGui(new GuiCollectionSystemsOptions(w));
	if (n == "screensaver") w->pushGui(new GuiGeneralScreensaverOptions(w, _("SCREENSAVER SETTINGS")));
	if (n == "slides") w->pushGui(new GuiSlideshowScreensaverOptions(w, _("SLIDESHOW SCREENSAVER").c_str()));
	if (n == "videos") w->pushGui(new GuiVideoScreensaverOptions(w, _("VIDEO SCREENSAVER").c_str()));
	if (n == "theme") GuiMenu::openThemeConfiguration(w, nullptr, nullptr);
	if (n == "emulators") classic(w)->openEmulatorSettings();
	if (n == "scraper") classic(w)->openScraperSettings();
	if (n == "input") classic(w)->openConfigInput();
	if (n == "detect") w->pushGui(new GuiDetectDevice(w, false, [] {}));
	if (n == "buttons") w->pushGui(new GuiInputConfig(w, InputManager::getInstance()->getInputConfigByDevice(DEVICE_KEYBOARD), true, [] {}));
	if (n == "meta" && f) w->pushGui(new GuiMetaDataEd(w, &f->getMetadata(), f->getMetadata().getMDD(), p, "Game.zip", [] {}, [] {}, f));
	if (n == "gamescraper" && f) w->pushGui(new GuiGameScraper(w, p, [](const ScraperSearchResult&) {}));
	if (n == "message") w->pushGui(new GuiMsgBox(w, _("ARE YOU SURE YOU WANT TO RESTART?"), _("YES"), nullptr, _("NO"), nullptr));
	if (n == "popup") w->displayNotificationMessage("A message at the top", 8000);
	if (n == "text") w->pushGui(new GuiTextEditPopup(w, "NAME", "abc", [](const std::string&) {}, false));
}
#endif
