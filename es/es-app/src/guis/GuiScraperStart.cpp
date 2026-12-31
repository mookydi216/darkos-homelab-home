#include <string>
#include "guis/GuiScraperStart.h"

#include "components/OptionListComponent.h"
#include "components/SwitchComponent.h"
#include "guis/GuiMsgBox.h"
#include "guis/GuiScraperMulti.h"
#include "views/ViewController.h"
#include "FileData.h"
#include "SystemData.h"
#include "scrapers/ThreadedScraper.h"
#include "utils/StringUtil.h"

// the old windows shouted: "ARE YOU SURE?" -> "Are you sure?"
static std::string calm_(const char* t) { return Utils::String::calm(_(t)); }

GuiScraperStart::GuiScraperStart(Window* window) : GuiComponent(window),
	mMenu(window, calm_("SCRAPE NOW"))
{
	mOverwriteMedias = true;

	addChild(&mMenu);

	// add filters (with first one selected)
	mFilters = std::make_shared< OptionListComponent<GameFilterFunc> >(mWindow, calm_("SCRAPE THESE GAMES"), false);
	mFilters->add(calm_("All Games"),
		[](SystemData*, FileData*) -> bool { return true; }, false);

	mFilters->add(calm_("Only missing medias"), [this](SystemData*, FileData* g) -> bool 
	{ 
		mOverwriteMedias = false;

		if (Settings::getInstance()->getString("Scraper") == "ScreenScraper")
		{
			if (!Settings::getInstance()->getString("ScrapperImageSrc").empty() && !Utils::FileSystem::exists(g->getMetadata().get("image")))
				return true;

			if (!Settings::getInstance()->getString("ScrapperThumbSrc").empty() && !Utils::FileSystem::exists(g->getMetadata().get("thumbnail")))
				return true;

			if (!Settings::getInstance()->getString("ScrapperLogoSrc").empty() && !Utils::FileSystem::exists(g->getMetadata().get("marquee")))
				return true;

			if (Settings::getInstance()->getBool("ScrapeVideos") && !Utils::FileSystem::exists(g->getMetadata().get("video")))
				return true;

			return false;
		}
		else
			return !Utils::FileSystem::exists(g->getMetadata().get("image"));

	}, true);

	mMenu.addWithLabel(calm_("FILTER"), mFilters);

	std::string currentSystem;

	if (ViewController::get()->getState().viewing == ViewController::GAME_LIST)
		currentSystem = ViewController::get()->getState().getSystem()->getName();

	//add systems (all with a platformid specified selected)
	mSystems = std::make_shared< OptionListComponent<SystemData*> >(mWindow, calm_("SCRAPE THESE SYSTEMS"), true);
	for(auto it = SystemData::sSystemVector.cbegin(); it != SystemData::sSystemVector.cend(); it++)
	{
		if ((*it)->isGroupSystem())
			continue;

		if (!(*it)->hasPlatformId(PlatformIds::PLATFORM_IGNORE))
			mSystems->add((*it)->getFullName(), *it,
				currentSystem.empty() ?
				!(*it)->getPlatformIds().empty() :
				(*it)->getName() == currentSystem && !(*it)->getPlatformIds().empty());
	}
	mMenu.addWithLabel(calm_("SYSTEMS"), mSystems);

	mApproveResults = std::make_shared<SwitchComponent>(mWindow);
	mApproveResults->setState(false);
	mMenu.addWithLabel(calm_("USER DECIDES ON CONFLICTS"), mApproveResults);

	mMenu.addButton(calm_("START"), calm_("START"), std::bind(&GuiScraperStart::pressedStart, this));
	mMenu.addButton(calm_("BACK"), calm_("BACK"), [&] { delete this; });

	mMenu.setPosition((Renderer::getScreenWidth() - mMenu.getSize().x()) / 2, Renderer::getScreenHeight() * 0.0f);
}

void GuiScraperStart::pressedStart()
{
	std::vector<SystemData*> sys = mSystems->getSelectedObjects();
	for(auto it = sys.cbegin(); it != sys.cend(); it++)
	{
		if((*it)->getPlatformIds().empty())
		{
			mWindow->pushGui(new GuiMsgBox(mWindow, 
				_(Utils::String::toUpper("Warning: some of your selected systems do not have a platform set. Results may be even more inaccurate than usual!\nContinue anyway?")), 
				calm_("YES"), std::bind(&GuiScraperStart::start, this), 
				calm_("NO"), nullptr));
			return;
		}
	}

	start();
}

void GuiScraperStart::start()
{
	std::queue<ScraperSearchParams> searches = getSearches(mSystems->getSelectedObjects(), mFilters->getSelected());

	if(searches.empty())
	{
		mWindow->pushGui(new GuiMsgBox(mWindow, calm_("NO GAMES FIT THAT CRITERIA.")));
	}
	else
	{
		if (ThreadedScraper::isRunning())
		{
			Window* window = mWindow;

			mWindow->pushGui(new GuiMsgBox(mWindow, calm_("SCRAPING IS RUNNING. DO YOU WANT TO STOP IT ?"), calm_("YES"), [this, window]
			{
				ThreadedScraper::stop();
			}, calm_("NO"), nullptr));

			return;
		}

		if (mApproveResults->getState())
		{
			GuiScraperMulti* gsm = new GuiScraperMulti(mWindow, searches, mApproveResults->getState());
			mWindow->pushGui(gsm);
		}
		else
			ThreadedScraper::start(mWindow, searches);

		delete this;
	}
}

std::queue<ScraperSearchParams> GuiScraperStart::getSearches(std::vector<SystemData*> systems, GameFilterFunc selector)
{
	std::queue<ScraperSearchParams> queue;
	for(auto sys = systems.cbegin(); sys != systems.cend(); sys++)
	{
		std::vector<FileData*> games = (*sys)->getRootFolder()->getFilesRecursive(GAME);
		for(auto game = games.cbegin(); game != games.cend(); game++)
		{
			if(selector((*sys), (*game)))
			{
				ScraperSearchParams search;
				search.game = *game;
				search.system = *sys;
				search.overWriteMedias = mOverwriteMedias;

				queue.push(search);
			}
		}
	}

	return queue;
}

bool GuiScraperStart::input(InputConfig* config, Input input)
{
	bool consumed = GuiComponent::input(config, input);
	if(consumed)
		return true;
	
	if(input.value != 0 && config->isMappedTo(BUTTON_BACK, input))
	{
		delete this;
		return true;
	}

	if(config->isMappedTo("start", input) && input.value != 0)
	{
		// close everything
		Window* window = mWindow;
		while(window->peekGui() && window->peekGui() != ViewController::get())
			delete window->peekGui();
	}


	return false;
}

std::vector<HelpPrompt> GuiScraperStart::getHelpPrompts()
{
	std::vector<HelpPrompt> prompts = mMenu.getHelpPrompts();
	prompts.push_back(HelpPrompt(BUTTON_BACK, calm_("BACK")));
	prompts.push_back(HelpPrompt("start", calm_("CLOSE")));
	return prompts;
}
