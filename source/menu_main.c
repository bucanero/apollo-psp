#include <unistd.h>
#include <string.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "menu_gui.h"
#include "libfont.h"
#include "ttf_render.h"
#include "psppad.h"
#include "common.h"
#include "utils.h"
#include "ps1card.h"
#include "lan_host.h"

extern save_list_t hdd_saves;
extern save_list_t usb_saves;
extern save_list_t vmc_saves;
extern save_list_t ftp_saves;
extern save_list_t online_saves;
extern save_list_t user_backup;

extern int close_app;

int menu_options_maxopt = 0;
int * menu_options_maxsel;

int menu_id = 0;												// Menu currently in
int menu_sel = 0;												// Index of selected item (use varies per menu)
int menu_old_sel[TOTAL_MENU_IDS] = { 0 };						// Previous menu_sel for each menu
int last_menu_id[TOTAL_MENU_IDS] = { 0 };						// Last menu id called (for returning)

save_entry_t* selected_entry;
code_entry_t* selected_centry;
int option_index = 0;
static hexedit_data_t hex_data;

void initMenuOptions(void)
{
	menu_options_maxopt = 0;
	while (menu_options[menu_options_maxopt].name)
	{
		menu_options[menu_options_maxopt].name = mini18n(menu_options[menu_options_maxopt].name);
		menu_options_maxopt++;
	}
	
	menu_options_maxsel = (int *)calloc(menu_options_maxopt, sizeof(int));
	
	for (int i = 0; i < menu_options_maxopt; i++)
	{
		if (menu_options[i].type == APP_OPTION_LIST)
		{
			while (menu_options[i].options[menu_options_maxsel[i]])
			{
				menu_options[i].options[menu_options_maxsel[i]] = mini18n(menu_options[i].options[menu_options_maxsel[i]]);
				menu_options_maxsel[i]++;
			}
		}
	}
}

static void sortUserSaves(save_list_t* save_list)
{
	if (apollo_config.doSort == SORT_BY_NAME)
		list_bubbleSort(save_list->list, &sortSaveList_Compare);
	else if (apollo_config.doSort == SORT_BY_TITLE_ID)
		list_bubbleSort(save_list->list, &sortSaveList_Compare_TitleID);
	else if (apollo_config.doSort == SORT_BY_TYPE)
		list_bubbleSort(save_list->list, &sortSaveList_Compare_Type);
}

static int ReloadUserSaves(save_list_t* save_list)
{
    init_loading_screen("Loading saves...");

	if (save_list->list)
	{
		UnloadGameList(save_list->list);
		save_list->list = NULL;
	}

	if (save_list->UpdatePath)
		save_list->UpdatePath(save_list->path);

	save_list->list = save_list->ReadList(save_list->path);
	sortUserSaves(save_list);

    stop_loading_screen();

	if (!save_list->list)
	{
		show_message(_("No save-games found"));
		return 0;
	}

	return list_count(save_list->list);
}

static code_entry_t* LoadRawPatch(void)
{
	char patchPath[256];
	code_entry_t* centry = calloc(1, sizeof(code_entry_t));

	centry->name = strdup(selected_entry->title_id);
	snprintf(patchPath, sizeof(patchPath), APOLLO_DATA_PATH "%s.savepatch", selected_entry->title_id);
	centry->codes = readTextFile(patchPath);

	return centry;
}

static code_entry_t* LoadOnlineSaveDetails(void)
{
	code_entry_t* centry = calloc(1, sizeof(code_entry_t));
	centry->name = strdup(selected_entry->title_id);
	centry->file = strdup(selected_centry->name+2);

	for (int i = 55, len = strlen(centry->file); i < len; i += 55)
		for (int j = i; j < len; j++)
			if (centry->file[j] == ' ')
			{
				centry->file[j] = '\n';
				i = j;
				break;
			}

	char url[256];

	asprintf(&centry->codes, "Game: %s\nTitle ID: %s\nFile: %s\n%s%s\n----- Details -----\n%s\n",
		selected_entry->name, selected_entry->title_id, selected_centry->file,
		url_to_display(selected_entry->path, url, sizeof(url)), selected_centry->file, centry->file);
	free(centry->file);
	centry->file = NULL;

	return centry;
}

static code_entry_t* LoadSaveDetails(const save_entry_t* save)
{
	code_entry_t* centry = calloc(1, sizeof(code_entry_t));
	centry->name = strdup(save->title_id);

	if (!get_save_details(save, &centry->codes))
		asprintf(&centry->codes, "Error getting details (%s)", save->name);

	LOG("%s", centry->codes);
	return (centry);
}

static void SetMenu(int id)
{
	switch (menu_id) //Leaving menu
	{
		case MENU_VMC_SAVES:
			if (id == MENU_MAIN_SCREEN)
			{
				LOG("Saving VMC changes...");
				UnloadGameList(vmc_saves.list);
				vmc_saves.list = NULL;
			}

		case MENU_ONLINE_DB: //Cheats Online Menu
			// leaving a LAN host: the next visit reads the configured database again
			// (MENU_VMC_SAVES falls through to here)
			if (menu_id == MENU_ONLINE_DB && lan_db_url[0] && id == MENU_MAIN_SCREEN)
			{
				lan_db_url[0] = 0;
				UnloadGameList(online_saves.list);
				online_saves.list = NULL;
			}
			// fall through

		case MENU_MAIN_SCREEN: //Main Menu
		case MENU_USB_SAVES: //USB Saves Menu
		case MENU_HDD_SAVES: //HHD Saves Menu
		case MENU_FTP_SAVES: //FTP Online Menu
		case MENU_USER_BACKUP: //Backup Menu
			if (menu_textures[icon_png_file_index].texture)
			{
				SDL_DestroyTexture(menu_textures[icon_png_file_index].texture);
				menu_textures[icon_png_file_index].texture = NULL;
			}
			break;

		case MENU_SETTINGS: //Options Menu
		case MENU_CREDITS: //About Menu
			break;

		case MENU_PATCHES: //Cheat Selection Menu
			// The patch menu's own screens (code options, hex editor, details)
			// come back to it: keep the flag until we leave to the save list
			if (selected_entry->flags & SAVE_FLAG_UPDATED &&
				id != MENU_PATCH_VIEW && id != MENU_CODE_OPTIONS && id != MENU_SAVE_DETAILS && id != MENU_HEX_EDITOR)
			{
				// Clear the flag before reloading: reloading the list frees
				// every entry, selected_entry included, and writing to it
				// afterwards corrupts whatever the new list allocated in its place.
				// A card that fails to save keeps the flag, and its changes in
				// memory, so leaving the save again retries.
				switch (id)
				{
				case MENU_VMC_SAVES:
					if (!saveMemoryCard(vmc_saves.path, 0, 0))
					{
						show_message("%s\n%s", _("Error! Couldn't save changes to:"), vmc_saves.path);
						break;
					}
					selected_entry->flags ^= SAVE_FLAG_UPDATED;
					ReloadUserSaves(&vmc_saves);
					break;
				
				case MENU_USB_SAVES:
					selected_entry->flags ^= SAVE_FLAG_UPDATED;
					ReloadUserSaves(&usb_saves);
					break;

				case MENU_HDD_SAVES:
					selected_entry->flags ^= SAVE_FLAG_UPDATED;
					ReloadUserSaves(&hdd_saves);
					break;

				default:
					selected_entry->flags ^= SAVE_FLAG_UPDATED;
					break;
				}
			}
			break;

		case MENU_SAVE_DETAILS:
			if (apollo_config.doAni)
				Draw_CheatsMenu_View_Ani_Exit();

			apollo_free_code_entry(selected_centry);
			break;

		case MENU_PATCH_VIEW: //Cheat View Menu
			if (apollo_config.doAni)
				Draw_CheatsMenu_View_Ani_Exit();
			break;

		case MENU_CODE_OPTIONS: //Cheat Option Menu
			if (apollo_config.doAni)
				Draw_CheatsMenu_Options_Ani_Exit();
			break;

		case MENU_HEX_EDITOR: //Hex Editor Menu
			//(hack) restore patch menu prev-id
			last_menu_id[MENU_PATCHES] = last_menu_id[MENU_HEX_EDITOR];
			last_menu_id[menu_id] = id;
			break;
	}
	
	switch (id) //going to menu
	{
		case MENU_MAIN_SCREEN: //Main Menu
			if (apollo_config.doAni || menu_id == MENU_MAIN_SCREEN) //if load animation
				Draw_MainMenu_Ani();
			break;

		case MENU_VMC_SAVES: //VMC Menu
			if (!vmc_saves.list && !ReloadUserSaves(&vmc_saves))
				return;

			if (apollo_config.doAni)
				Draw_UserCheatsMenu_Ani(&vmc_saves);
			break;

		case MENU_USB_SAVES: //USB saves Menu
			if (!usb_saves.list && !ReloadUserSaves(&usb_saves))
				return;
			
			if (apollo_config.doAni)
				Draw_UserCheatsMenu_Ani(&usb_saves);
			break;

		case MENU_HDD_SAVES: //HDD saves Menu
			if (!hdd_saves.list)
				ReloadUserSaves(&hdd_saves);
			
			if (apollo_config.doAni)
				Draw_UserCheatsMenu_Ani(&hdd_saves);
			break;

		case MENU_ONLINE_DB: //Cheats Online Menu
			if (!network_up())
			{
				show_message("%s\n\n%s", _("Network is not available!"), _("Please connect to a network first."));
				return;
			}

			if (!online_saves.list && !ReloadUserSaves(&online_saves))
				return;

			if (apollo_config.doAni)
				Draw_UserCheatsMenu_Ani(&online_saves);
			break;

		case MENU_FTP_SAVES: //FTP Online Menu
			if (!apollo_config.ftp_url[0])
			{
				show_message(_("No FTP Server URL set"));
				return;
			}

			if (!network_up())
			{
				show_message("%s\n\n%s", _("Network is not available!"), _("Please connect to a network first."));
				return;
			}

			if (ftp_saves.list && menu_id == MENU_MAIN_SCREEN)
			{
				UnloadGameList(ftp_saves.list);
				ftp_saves.list = NULL;
			}

			if (!ftp_saves.list && !ReloadUserSaves(&ftp_saves))
				return;

			if (apollo_config.doAni)
				Draw_UserCheatsMenu_Ani(&ftp_saves);
			break;

		case MENU_CREDITS: //About Menu
			if (apollo_config.doAni)
				Draw_AboutMenu_Ani();
			break;

		case MENU_SETTINGS: //Options Menu
			if (apollo_config.doAni)
				Draw_OptionsMenu_Ani();
			break;

		case MENU_USER_BACKUP: //User Backup Menu
			if (!user_backup.list && !ReloadUserSaves(&user_backup))
				return;

			if (apollo_config.doAni)
				Draw_UserCheatsMenu_Ani(&user_backup);
			break;

		case MENU_PATCHES: //Cheat Selection Menu
			//if entering from game list, don't keep index, otherwise keep
			if (menu_id == MENU_USB_SAVES || menu_id == MENU_HDD_SAVES || menu_id == MENU_ONLINE_DB ||
				menu_id == MENU_VMC_SAVES || menu_id == MENU_FTP_SAVES || menu_id == MENU_USER_BACKUP)
				menu_old_sel[MENU_PATCHES] = 0;

			char iconfile[256] = {0};

			if (menu_textures[icon_png_file_index].texture)
			{
				SDL_DestroyTexture(menu_textures[icon_png_file_index].texture);
				menu_textures[icon_png_file_index].texture = NULL;
			}

			if (selected_entry->flags & SAVE_FLAG_ONLINE)
			{
				// other databases' icons (a LAN host's, ...) aren't the official ones: their own file, always downloaded
				int official = is_official_db(selected_entry->path);

				snprintf(iconfile, sizeof(iconfile), APOLLO_LOCAL_CACHE "%s%s.PNG", official ? "" : "URL_", selected_entry->title_id);
				if (!official)
					unlink_secure(iconfile);

				if (selected_entry->flags & SAVE_FLAG_PSP && file_exists(iconfile) != SUCCESS)
					http_download(selected_entry->path, "ICON0.PNG", iconfile, 1);

				if (selected_entry->flags & SAVE_FLAG_PS1 && file_exists(iconfile) != SUCCESS)
					http_download(selected_entry->path, "icon0.png", iconfile, 1);
			}
			else if (selected_entry->flags & SAVE_FLAG_VMC)
			{
				uint8_t* icon = getIconRGBA(selected_entry->blocks, 0);
				LoadRawTexture(icon_png_file_index, icon, 16, 16);
				menu_textures[icon_png_file_index].height = 48;
				menu_textures[icon_png_file_index].width = 48;
				free(icon);
			}
			else if (selected_entry->flags & (SAVE_FLAG_PSP | SAVE_FLAG_PS1))
				snprintf(iconfile, sizeof(iconfile), "%sICON0.PNG", selected_entry->path);

			if (iconfile[0] && file_exists(iconfile) == SUCCESS)
				LoadMenuTexture(iconfile, icon_png_file_index);

			// PS1 icons are 16x16: draw them 3x, like memory card (VMC) icons
			if ((selected_entry->flags & SAVE_FLAG_PS1) && menu_textures[icon_png_file_index].texture &&
				menu_textures[icon_png_file_index].width <= 16 && menu_textures[icon_png_file_index].height <= 16)
			{
				menu_textures[icon_png_file_index].height = 48;
				menu_textures[icon_png_file_index].width = 48;
			}

			if (apollo_config.doAni && menu_id != MENU_PATCH_VIEW && menu_id != MENU_CODE_OPTIONS)
				Draw_CheatsMenu_Selection_Ani();
			break;

		case MENU_PATCH_VIEW: //Cheat View Menu
			menu_old_sel[MENU_PATCH_VIEW] = 0;
			if (apollo_config.doAni)
				Draw_CheatsMenu_View_Ani(_("Patch view"));
			break;

		case MENU_SAVE_DETAILS: //Save Detail View Menu
			menu_old_sel[MENU_SAVE_DETAILS] = 0;
			if (apollo_config.doAni)
				Draw_CheatsMenu_View_Ani(selected_entry->name);
			break;

		case MENU_CODE_OPTIONS: //Cheat Option Menu
			menu_old_sel[MENU_CODE_OPTIONS] = 0;
			if (apollo_config.doAni)
				Draw_CheatsMenu_Options_Ani();
			break;

		case MENU_HEX_EDITOR: //Hex Editor Menu
			//(hack) save patch menu prev-id
			last_menu_id[MENU_HEX_EDITOR] = last_menu_id[MENU_PATCHES];
			last_menu_id[menu_id] = id;

			if (apollo_config.doAni)
				Draw_HexEditor_Ani(&hex_data);
			break;
	}
	
	menu_old_sel[menu_id] = menu_sel;
	if (last_menu_id[menu_id] != id)
		last_menu_id[id] = menu_id;
	menu_id = id;
	
	menu_sel = menu_old_sel[menu_id];
}

static void move_selection_back(int game_count, int steps)
{
	menu_sel -= steps;
	if ((menu_sel == -1) && (steps == 1))
		menu_sel = game_count - 1;
	else if (menu_sel < 0)
		menu_sel = 0;
}

static void move_selection_fwd(int game_count, int steps)
{
	menu_sel += steps;
	if ((menu_sel == game_count) && (steps == 1))
		menu_sel = 0;
	else if (menu_sel >= game_count)
		menu_sel = game_count - 1;
}

static int updatePadSelection(int total)
{
	if(pspPadGetButtonHold(PSP_CTRL_UP))
		move_selection_back(total, 1);

	else if(pspPadGetButtonHold(PSP_CTRL_DOWN))
		move_selection_fwd(total, 1);

	else if (pspPadGetButtonHold(PSP_CTRL_LEFT))
		move_selection_back(total, 5);

	else if (pspPadGetButtonHold(PSP_CTRL_LTRIGGER))
		move_selection_back(total, 25);

//	else if (pspPadGetButtonHold(PSP_CTRL_L2))
//		menu_sel = 0;

	else if (pspPadGetButtonHold(PSP_CTRL_RIGHT))
		move_selection_fwd(total, 5);

	else if (pspPadGetButtonHold(PSP_CTRL_RTRIGGER))
		move_selection_fwd(total, 25);

//	else if (pspPadGetButtonHold(PSP_CTRL_R2))
//		menu_sel = total - 1;

	else return 0;

	return 1;
}

/*
 * SELECT on the Online DB (or FTP backup) list: show the next platform, in
 * the order all -> PSP -> PS1 -> all. Platforms with nothing to show are
 * skipped, and if nothing loads at all the current list stays.
 */
static void cycleOnlineFilter(save_list_t* save_list)
{
	list_t* list = NULL;
	int filter = online_filter;

	init_loading_screen("Loading saves...");
	for (int i = 0; i < ONLINE_FILTER_COUNT && !list; i++)
	{
		filter = (filter + 1) % ONLINE_FILTER_COUNT;
		list = ReadOnlineListFiltered(save_list->path, filter);
	}
	stop_loading_screen();

	if (!list)
		return;

	UnloadGameList(save_list->list);
	save_list->list = list;
	sortUserSaves(save_list);
	menu_sel = 0;
	online_filter = filter;
}

static void doSaveMenu(save_list_t * save_list)
{
	if (updatePadSelection(list_count(save_list->list)))
		(void)0;

	else if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
	{
		SetMenu(MENU_MAIN_SCREEN);
		return;
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_CROSS))
	{
		selected_entry = list_get_item(save_list->list, menu_sel);

		if (selected_entry->type == FILE_TYPE_VMC && selected_entry->flags & SAVE_FLAG_VMC)
		{
			strncpy(vmc_saves.path, selected_entry->path, sizeof(vmc_saves.path));
			SetMenu(MENU_VMC_SAVES);
			return;
		}

		if (!selected_entry->codes && !save_list->ReadCodes(selected_entry))
		{
			show_message("%s\n%s", _("No data found in folder:"), selected_entry->path);
			return;
		}

		if (apollo_config.doSort &&
			((save_list->id == MENU_USER_BACKUP) || (save_list->id == MENU_ONLINE_DB)))
			list_bubbleSort(selected_entry->codes, &sortCodeList_Compare);

		SetMenu(MENU_PATCHES);
		return;
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_TRIANGLE) && save_list->UpdatePath)
	{
		selected_entry = list_get_item(save_list->list, menu_sel);
		if (selected_entry->type != FILE_TYPE_MENU)
		{
			selected_centry = LoadSaveDetails(selected_entry);
			SetMenu(MENU_SAVE_DETAILS);
			return;
		}
	}
	// Check the list first: reading a press clears it, so the SELECT branch
	// below would never see it
	else if ((save_list->id == MENU_ONLINE_DB || save_list->id == MENU_FTP_SAVES) && pspPadGetButtonPressed(PSP_CTRL_SELECT))
	{
		cycleOnlineFilter(save_list);
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_SELECT) &&
		(save_list->id == MENU_HDD_SAVES || save_list->id == MENU_USB_SAVES || save_list->id == MENU_VMC_SAVES))
	{
		selected_entry = list_get_item(save_list->list, menu_sel);
		if (selected_entry->type != FILE_TYPE_MENU && selected_entry->type != FILE_TYPE_VMC)
			selected_entry->flags ^= SAVE_FLAG_SELECTED;
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_SQUARE))
	{
		ReloadUserSaves(save_list);
	}

	Draw_UserCheatsMenu(save_list, menu_sel, 0xFF);
}

static void doMainMenu(void)
{
	// Check the pads.
	if(pspPadGetButtonHold(PSP_CTRL_LEFT))
		move_selection_back(MENU_CREDITS, 1);

	else if(pspPadGetButtonHold(PSP_CTRL_RIGHT))
		move_selection_fwd(MENU_CREDITS, 1);

	else if (pspPadGetButtonPressed(PSP_CTRL_CROSS))
	{
		SetMenu(menu_sel+1);
		drawScene();
		return;
	}

	else if(pspPadGetButtonPressed(PSP_CTRL_CIRCLE) && show_dialog(DIALOG_TYPE_YESNO, _("Exit to XMB?")))
		close_app = 1;
	
	Draw_MainMenu();
}

static void doAboutMenu(void)
{
	static int ll = 0;
	// Check the pads.
	if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
	{
		if (ll)
			apollo_config.music = (ll & 0x01);

		ll = 0;
		SetMenu(MENU_MAIN_SCREEN);
		return;
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_START))
	{
		show_message("Apollo Save Tool %s v%s\nPatch Engine v%s\nAccount ID: %016" PRIX64, APOLLO_PLATFORM, APOLLO_VERSION, APOLLO_LIB_VERSION, apollo_config.account_id);
		return;
	}
	else if (!ll && pspPadGetButtonPressed(PSP_CTRL_SELECT))
	{
		ll = (0x02 | apollo_config.music);
		apollo_config.music = 1;
	}

	Draw_AboutMenu(ll);
}

static void doOptionsMenu(void)
{
	// Check the pads.
	if(pspPadGetButtonHold(PSP_CTRL_UP))
		move_selection_back(menu_options_maxopt, 1);

	else if(pspPadGetButtonHold(PSP_CTRL_DOWN))
		move_selection_fwd(menu_options_maxopt, 1);

	else if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
	{
		save_app_settings(&apollo_config);
		set_ttf_window(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, WIN_SKIP_LF);
		SetMenu(MENU_MAIN_SCREEN);
		return;
	}
	else if (pspPadGetButtonHold(PSP_CTRL_LEFT))
	{
		if (menu_options[menu_sel].type == APP_OPTION_LIST)
		{
			if (*menu_options[menu_sel].value > 0)
				(*menu_options[menu_sel].value)--;
			else
				*menu_options[menu_sel].value = menu_options_maxsel[menu_sel] - 1;
		}
		else if (menu_options[menu_sel].type == APP_OPTION_INC)
			(*menu_options[menu_sel].value)--;
		
		if (menu_options[menu_sel].type != APP_OPTION_CALL)
			menu_options[menu_sel].callback(*menu_options[menu_sel].value);
	}
	else if (pspPadGetButtonHold(PSP_CTRL_RIGHT))
	{
		if (menu_options[menu_sel].type == APP_OPTION_LIST)
		{
			if (*menu_options[menu_sel].value < (menu_options_maxsel[menu_sel] - 1))
				*menu_options[menu_sel].value += 1;
			else
				*menu_options[menu_sel].value = 0;
		}
		else if (menu_options[menu_sel].type == APP_OPTION_INC)
			*menu_options[menu_sel].value += 1;

		if (menu_options[menu_sel].type != APP_OPTION_CALL)
			menu_options[menu_sel].callback(*menu_options[menu_sel].value);
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_CROSS))
	{
		if (menu_options[menu_sel].type == APP_OPTION_BOOL)
			menu_options[menu_sel].callback(*menu_options[menu_sel].value);

		else if (menu_options[menu_sel].type == APP_OPTION_CALL)
			menu_options[menu_sel].callback(0);
	}
	
	Draw_OptionsMenu();
}

static void doHexEditor(void)
{
	// Check the pads.
	if(pspPadGetButtonHold(PSP_CTRL_UP))
	{
		if (hex_data.pos >= 0x10)
			hex_data.pos -= 0x10;
	}
	else if(pspPadGetButtonHold(PSP_CTRL_DOWN))
	{
		if (hex_data.pos + 0x10 < hex_data.size)
			hex_data.pos += 0x10;
	}
	else if (pspPadGetButtonHold(PSP_CTRL_LEFT))
	{
		if (hex_data.low_nibble)
			hex_data.low_nibble ^= 1;

		else if (hex_data.pos > 0)
		{
			hex_data.pos--;
			hex_data.low_nibble ^= 1;
		}
	}
	else if (pspPadGetButtonHold(PSP_CTRL_RIGHT))
	{
		if (!hex_data.low_nibble)
			hex_data.low_nibble ^= 1;

		else if (hex_data.pos + 1 < hex_data.size)
		{
			hex_data.pos++;
			hex_data.low_nibble ^= 1;
		}
	}
	else if (pspPadGetButtonHold(PSP_CTRL_LTRIGGER))
	{
		hex_data.pos -= 0x120;
		if (hex_data.pos < 0)
			hex_data.pos = 0;
	}
	else if (pspPadGetButtonHold(PSP_CTRL_RTRIGGER))
	{
		if (hex_data.pos + 0x120 < hex_data.size)
			hex_data.pos += 0x120;
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_START))
		hex_data.pos = 0;
	else if (pspPadGetButtonPressed(PSP_CTRL_SELECT))
		hex_data.pos = hex_data.size - 1;

	else if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
	{
		if (selected_entry->flags & SAVE_FLAG_VMC)
		{
			if (show_dialog(DIALOG_TYPE_YESNO, _("Save changes to %s?"), strrchr(hex_data.filepath, '/') + 1) &&
				setRawSaveBytes(selected_entry->blocks, hex_data.data, hex_data.size))
				selected_entry->flags |= SAVE_FLAG_UPDATED;
		}
		else if (show_dialog(DIALOG_TYPE_YESNO, _("Save changes to %s?"), strrchr(hex_data.filepath, '/') + 1) &&
			(write_buffer(hex_data.filepath, hex_data.data, hex_data.size) == SUCCESS))
		{
			option_value_t* optval = list_get_item(selected_centry->options[option_index].opts, menu_sel);
			optval->value[1] = CMD_IMPORT_DATA_FILE;
			execCodeCommand(selected_centry, optval->value+1);
		}
		free(hex_data.data);

		SetMenu(MENU_PATCHES);
		return;
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_CROSS))
	{
		if ((hex_data.data[hex_data.pos] & (0xF0 >> hex_data.low_nibble * 4)) == (0xF0 >> hex_data.low_nibble * 4))
			hex_data.data[hex_data.pos] &= (0x0F << hex_data.low_nibble * 4);
		else
			hex_data.data[hex_data.pos] += (0x10 >> hex_data.low_nibble * 4);
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_SQUARE))
	{
		if ((hex_data.data[hex_data.pos] & (0xF0 >> hex_data.low_nibble * 4)) == 0)
			hex_data.data[hex_data.pos] |= (0xF0 >> hex_data.low_nibble * 4);
		else
			hex_data.data[hex_data.pos] -= (0x10 >> hex_data.low_nibble * 4);
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_TRIANGLE))
	{
		// open msg dialog, ask for search value, then search for next occurrence of bytes
		char search_str[21] = "";
		uint8_t* find;
		int found = 0;

		if (osk_dialog_get_text(_("Search bytes (hex)"), search_str, sizeof(search_str)) &&
			(find = x_to_u8_buffer(search_str)) != NULL)
		{
			LOG("Searching hex: '%s'", search_str);
			for (size_t i = hex_data.pos, find_len = strlen(search_str)/2; (i + find_len) <= hex_data.size; i++)
			{
				if (memcmp(hex_data.data + i, find, find_len) == 0)
				{
					hex_data.pos = i;
					found = 1;
					break;
				}
			}
			free(find);

			if (!found)
				show_message("%s%s", _("Value not found: 0x"), search_str);
		}
	}

	if ((hex_data.pos < hex_data.start) || (hex_data.pos >= hex_data.start + 0x120))
		hex_data.start = (hex_data.pos) & ~15;

	Draw_HexEditor(&hex_data);
}

static int count_code_lines(const char * str)
{
	//Calc max
	int max = 0;

	for(max = 0; *str; ++str)
		max += (*str == '\n');

	if (max <= 0)
		max = 1;

	return max;
}

static void doPatchViewMenu(void)
{
	// Check the pads.
	if (updatePadSelection(count_code_lines(selected_centry->codes)))
		(void)0;

	else if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
	{
		SetMenu(last_menu_id[MENU_PATCH_VIEW]);
		return;
	}
	
	Draw_CheatsMenu_View(_("Patch view"));
}

static void doCodeOptionsMenu(void)
{
    code_entry_t* code = selected_centry;
	// Check the pads.
	if(pspPadGetButtonHold(PSP_CTRL_UP))
		move_selection_back(list_count(selected_centry->options[option_index].opts), 1);

	else if(pspPadGetButtonHold(PSP_CTRL_DOWN))
		move_selection_fwd(list_count(selected_centry->options[option_index].opts), 1);

	else if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
	{
		code->activated = 0;
		SetMenu(last_menu_id[MENU_CODE_OPTIONS]);
		return;
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_CROSS))
	{
		code->options[option_index].sel = menu_sel;

		if (code->type == PATCH_COMMAND)
		{
			option_value_t* optval = list_get_item(code->options[option_index].opts, menu_sel);

			if (optval->value[0] == CMD_HEX_EDIT_FILE && selected_entry->flags & SAVE_FLAG_VMC)
			{
				uint32_t len;

				// Edit the PS1 save data (no header) directly from the memory card
				memset(&hex_data, 0, sizeof(hex_data));
				snprintf(hex_data.filepath, sizeof(hex_data.filepath), "VMC/%s", optval->name);
				hex_data.data = getSaveBytes(selected_entry->blocks, &len);
				hex_data.size = len - PS1CARD_HEADER_SIZE;
				memmove(hex_data.data, hex_data.data + PS1CARD_HEADER_SIZE, hex_data.size);
				code->activated = 0;

				SetMenu(MENU_HEX_EDITOR);
				return;
			}

			if (optval->value[0] == CMD_HEX_EDIT_FILE)
			{
				optval->value[1] = CMD_DECRYPT_FILE;
				execCodeCommand(code, optval->value+1);

				memset(&hex_data, 0, sizeof(hex_data));
				snprintf(hex_data.filepath, sizeof(hex_data.filepath), APOLLO_USER_PATH "%s/%s", USER_STORAGE_DEV, selected_entry->dir_name, optval->name);
				// The editor needs at least one byte to put its cursor on
				if (read_buffer(hex_data.filepath, &hex_data.data, &hex_data.size) < 0 || !hex_data.size)
				{
					if (hex_data.data && !hex_data.size)
						free(hex_data.data);

					show_message("%s\n%s", _("Failed to load:"), hex_data.filepath);
					SetMenu(last_menu_id[MENU_CODE_OPTIONS]);
					return;
				}

				SetMenu(MENU_HEX_EDITOR);
				return;
			}

			execCodeCommand(code, optval->value);
		}

		option_index++;
		
		if (option_index >= code->options_count)
		{
			SetMenu(last_menu_id[MENU_CODE_OPTIONS]);
			return;
		}
		else
			menu_sel = 0;
	}
	
	Draw_CheatsMenu_Options();
}

static void doSaveDetailsMenu(void)
{
	// Check the pads.
	if (updatePadSelection(count_code_lines(selected_centry->codes)))
		(void)0;

	if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
	{
		SetMenu(last_menu_id[MENU_SAVE_DETAILS]);
		return;
	}
	
	Draw_CheatsMenu_View(selected_entry->name);
}

static void openLanHost(void)
{
	if (online_saves.list)
	{
		UnloadGameList(online_saves.list);
		online_saves.list = NULL;
	}

	SetMenu(MENU_ONLINE_DB);

	// the host's lists couldn't be read: stay here
	if (menu_id != MENU_ONLINE_DB)
	{
		lan_db_url[0] = 0;
		return;
	}

	// SetMenu() only records where a menu was opened from when that isn't the
	// menu it was opened from itself: opened here, from the patch menu, leaving
	// a game would come back here. The Online DB's own way back is the main screen.
	last_menu_id[MENU_ONLINE_DB] = MENU_MAIN_SCREEN;
}

static void doPatchMenu(void)
{
	// Check the pads.
	if (updatePadSelection(list_count(selected_entry->codes)))
		(void)0;

	else if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
	{
		SetMenu(last_menu_id[MENU_PATCHES]);
		return;
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_CROSS))
	{
		selected_centry = list_get_item(selected_entry->codes, menu_sel);

		if (selected_centry->type != PATCH_NULL && !(selected_centry->flags & APOLLO_CODE_FLAG_DISABLED))
			selected_centry->activated = !selected_centry->activated;

		if (selected_centry->type == PATCH_COMMAND)
			execCodeCommand(selected_centry, selected_centry->codes);

		// "LAN Save Sharing: Connect to a host" picked a host: browse it in the save database menu
		if (lan_connect_request)
		{
			lan_connect_request = 0;
			openLanHost();
			return;
		}

		if (selected_centry->activated)
		{
			// Only activate Required codes if a cheat is selected
			if (selected_centry->type == PATCH_GAMEGENIE || selected_centry->type == PATCH_BSD || selected_centry->type == PATCH_PYTHON)
			{
				code_entry_t* code;
				list_node_t* node;

				for (node = list_head(selected_entry->codes); (code = list_get(node)); node = list_next(node))
					if (code->flags & APOLLO_CODE_FLAG_REQUIRED && !(code->flags & APOLLO_CODE_FLAG_DISABLED) && code->options_count == 0)
						code->activated = 1;
			}
			
			if (selected_centry->options)
			{
				option_index = 0;
				SetMenu(MENU_CODE_OPTIONS);
				return;
			}

			if (selected_centry->codes[0] == CMD_DELETE_SAVE)
			{
				selected_centry->activated = 0;
				SetMenu(last_menu_id[MENU_PATCHES]);
				return;
			}

			if (selected_centry->codes[0] == CMD_VIEW_RAW_PATCH)
			{
				selected_centry->activated = 0;
				selected_centry = LoadRawPatch();
				SetMenu(MENU_SAVE_DETAILS);
				return;
			}

			if (selected_centry->codes[0] == CMD_VIEW_DETAILS)
			{
				selected_centry->activated = 0;
				selected_centry = LoadSaveDetails(selected_entry);
				SetMenu(MENU_SAVE_DETAILS);
				return;
			}
		}
	}
	else if (pspPadGetButtonPressed(PSP_CTRL_TRIANGLE))
	{
		selected_centry = list_get_item(selected_entry->codes, menu_sel);

		if (selected_entry->flags & SAVE_FLAG_ONLINE)
		{
			selected_centry = LoadOnlineSaveDetails();
			SetMenu(MENU_SAVE_DETAILS);
			return;
		}

		if (selected_centry->type == PATCH_GAMEGENIE || selected_centry->type == PATCH_BSD || selected_centry->type == PATCH_PYTHON)
		{
			SetMenu(MENU_PATCH_VIEW);
			return;
		}
	}
	
	Draw_CheatsMenu_Selection(menu_sel, 0xFFFFFFFF);
}

// Resets new frame
void drawScene(void)
{
	switch (menu_id)
	{
		case MENU_MAIN_SCREEN:
			doMainMenu();
			break;

		case MENU_VMC_SAVES: //VMC Menu
			doSaveMenu(&vmc_saves);
			break;

		case MENU_USB_SAVES: //USB Saves Menu
			doSaveMenu(&usb_saves);
			break;

		case MENU_HDD_SAVES: //HDD Saves Menu
			doSaveMenu(&hdd_saves);
			break;

		case MENU_ONLINE_DB: //Online Saves Menu
			doSaveMenu(&online_saves);
			break;

		case MENU_FTP_SAVES: //FTP Saves Menu
			doSaveMenu(&ftp_saves);
			break;

		case MENU_CREDITS: //About Menu
			doAboutMenu();
			break;

		case MENU_SETTINGS: //Options Menu
			doOptionsMenu();
			break;

		case MENU_USER_BACKUP: //User Backup Menu
			doSaveMenu(&user_backup);
			break;

		case MENU_PATCHES: //Cheats Selection Menu
			doPatchMenu();
			break;

		case MENU_PATCH_VIEW: //Cheat View Menu
			doPatchViewMenu();
			break;

		case MENU_CODE_OPTIONS: //Cheat Option Menu
			doCodeOptionsMenu();
			break;

		case MENU_SAVE_DETAILS: //Save Details Menu
			doSaveDetailsMenu();
			break;

		case MENU_HEX_EDITOR: //Hex Editor Menu
			doHexEditor();
			break;
	}
}
