#pragma once
#ifndef ES_APP_HOME_ROWS_H
#define ES_APP_HOME_ROWS_H

#include "home/Pages.h"

#define HOMELAB_HOME_VERSION "1.0"

// The quick panel's program answers with its pages as text, so Wi-Fi, Bluetooth and the Homelab need no second version here
namespace Panel
{
	bool there();                 // is the quick panel installed?
	bool homelab();               // is this console connected to a Homelab?
	void open();                  // show the panel itself
	typedef std::function<void(const std::vector<std::string>&)> Answer;
	// asks in the background; the answer comes back through deliver(), unless "who" is gone by then
	void ask(const std::vector<std::string>& args, const std::string& typed, const std::weak_ptr<int>& who, const Answer& answer);
	void deliver();
	std::string step();           // what it is doing right now, "Connecting"
}

struct Setting
{
	enum Kind { HEAD, INFO, ACTION, PAGE, SWITCH, CHOICE, SLIDER, TEXT };
	Kind kind;
	std::string label, right, note, id, picture;   // picture: a file, shown small in front of the words
	int value;
	std::vector<std::string> options;
	std::function<void(int)> change;
	std::function<void()> act;
	std::function<void(const std::string&)> typed;

	static Setting head(const std::string& l);
	static Setting info(const std::string& l, const std::string& r = "", const std::string& n = "");
	static Setting action(const std::string& l, const std::function<void()>& f, const std::string& r = "", const std::string& n = "");
	static Setting page(const std::string& l, const std::function<void()>& f, const std::string& r = "", const std::string& n = "");
	static Setting toggle(const std::string& l, bool on, const std::function<void(int)>& f, const std::string& n = "");
	static Setting choice(const std::string& l, const std::vector<std::string>& o, int at, const std::function<void(int)>& f, const std::string& n = "");
	static Setting slider(const std::string& l, int percent, const std::function<void(int)>& f, const std::string& n = "");
};
typedef std::vector<Setting> Settings_;

// A list of settings; pages open inside it and Back goes to the one before
class RowList
{
public:
	RowList(Window* w);
	void open(const std::string& title, const std::function<Settings_()>& make);   // first page
	void push(const std::string& title, const std::function<Settings_()>& make);   // a page inside
	void openPanel(const std::string& page, const std::string& title);
	void pushPanel(const std::string& page, const std::string& title);
	bool back();                                  // false: this was the first page
	void reload();
	bool press(Page::Key k);                      // false: not for this list
	void update(int ms);
	void draw(float x, float y, float w, float h, bool active);
	const std::string& title() const;
	size_t depth() const { return mStack.size(); }
	std::string okText() const;

private:
	struct Level { std::string title, panel; std::function<Settings_()> make; Settings_ rows; int at; float scroll; bool loading; std::map<std::string, float> on; };
	static float height(const Setting& s);
	void load(Level& l);
	void read(const std::string& panel, const std::vector<std::string>& lines);
	void send(const Setting& s, const std::string& value, const std::string& typed);
	void step(int by);

	Window* mWindow;
	std::vector<Level> mStack;
	std::shared_ptr<int> mAlive;
	int mBusy;
	std::string mBusyId;
};

class SettingsPage : public Page
{
public:
	SettingsPage(Window* w, const std::string& at);
	~SettingsPage();
	void render(const Transform4x4f& t) override;
	void update(int ms) override;
	void topWindow(bool isTop) override;
	static bool sReload; // the lists have to be read again when the settings close

protected:
	void press(Key k) override;
	void select() override;

private:
	struct Group { std::string name; std::function<void()> open; };
	void groups();
	void display();
	void sound();
	void library();
	void look();
	void system();
	void tools(const std::string& folder, const std::string& title);

	std::vector<Group> mGroups;
	int mAt;
	bool mInside;
	int mFetch;   // new startup pictures: 0 not looked, 1 looking, 2 looked, 3 no answer
	bool mArt = false;  // pictures are being fetched
	int mArtNext = 0;
	void pictures();
	RowList mRows;
};

#endif
