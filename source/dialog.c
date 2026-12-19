#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <psputility.h>
#include <pspgu.h>
#include <pspdisplay.h>
#include <pspnet_apctl.h>

#include <mini18n.h>

#include "menu.h"
#include "saves.h"
#include "libfont.h"
#include "psppad.h"

#define PSP_UTILITY_OSK_MAX_TEXT_LENGTH			(512)

int init_loading_screen(const char* msg);
void stop_loading_screen(void);

static char progress_bar[128];
static char disp_list[0x10000] __attribute__((aligned(64)));

static void drawDialogBackground(void)
{
    sceGuStart(GU_DIRECT, disp_list);
    sceGuClearColor(0xFF404040);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT);
    sceGuFinish();
    sceGuSync(0, 0);
}

static void ConfigureDialog(pspUtilityDialogCommon *dialog, size_t dialog_size)
{
    memset(dialog, 0, sizeof(pspUtilityDialogCommon));

    dialog->size = dialog_size;
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_LANGUAGE, &dialog->language); // Prompt language
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_UNKNOWN, &dialog->buttonSwap); // X/O button swap
    dialog->graphicsThread = 0x11;
    dialog->accessThread = 0x13;
    dialog->fontThread = 0x12;
    dialog->soundThread = 0x10;
}

int show_dialog(int tdialog, const char * format, ...)
{
    pspUtilityMsgDialogParams dialog;
    va_list opt;

    memset(&dialog, 0, sizeof(dialog));
    ConfigureDialog(&dialog.base, sizeof(dialog));
    dialog.mode = PSP_UTILITY_MSGDIALOG_MODE_TEXT;
    dialog.options = PSP_UTILITY_MSGDIALOG_OPTION_TEXT;
    if(tdialog)
        dialog.options |= PSP_UTILITY_MSGDIALOG_OPTION_YESNO_BUTTONS|PSP_UTILITY_MSGDIALOG_OPTION_DEFAULT_NO;		

    va_start(opt, format);
    vsnprintf(dialog.message, sizeof(dialog.message), format, opt);
    va_end(opt);

    if (sceUtilityMsgDialogInitStart(&dialog) < 0)
        return 0;

    do {
        drawDialogBackground();

        tdialog = sceUtilityMsgDialogGetStatus();
        switch(tdialog)
        {
            case PSP_UTILITY_DIALOG_VISIBLE:
                sceUtilityMsgDialogUpdate(1);
                break;

            case PSP_UTILITY_DIALOG_QUIT:
                sceUtilityMsgDialogShutdownStart();
                break;
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    } while (tdialog != PSP_UTILITY_DIALOG_FINISHED);

    return (dialog.buttonPressed == PSP_UTILITY_MSGDIALOG_RESULT_YES);
}

void init_progress_bar(const char* msg)
{
    SetExtraSpace(0);
    SetCurrentFont(font_console_6x10);
    strncpy(progress_bar, msg, sizeof(progress_bar) - 1);
    init_loading_screen(progress_bar);
    SetFontSize(6, 10);
}

void end_progress_bar(void)
{
    stop_loading_screen();
    SetCurrentFont(font_adonais_regular);
    SetExtraSpace(-10);
}

void update_progress_bar(uint64_t progress, const uint64_t total_size, const char* msg)
{
    float bar_value = (100.0f * ((double) progress)) / ((double) (total_size ? total_size : ~0));

    snprintf(progress_bar, sizeof(progress_bar), "%44.0f%%", bar_value);
    bar_value /= 2.5f;

    for (int i = 0; i < 40; i++)
        progress_bar[i] = (i+1 <= (int)bar_value) ? '\xDB' : '\xB0';
}

static int convert_to_utf16(const char* utf8, uint16_t* utf16, uint32_t available)
{
    int count = 0;
    while (*utf8)
    {
        uint8_t ch = (uint8_t)*utf8++;
        uint32_t code;
        uint32_t extra;

        if (ch < 0x80)
        {
            code = ch;
            extra = 0;
        }
        else if ((ch & 0xe0) == 0xc0)
        {
            code = ch & 31;
            extra = 1;
        }
        else if ((ch & 0xf0) == 0xe0)
        {
            code = ch & 15;
            extra = 2;
        }
        else
        {
            // TODO: this assumes there won't be invalid utf8 codepoints
            code = ch & 7;
            extra = 3;
        }

        for (uint32_t i=0; i<extra; i++)
        {
            uint8_t next = (uint8_t)*utf8++;
            if (next == 0 || (next & 0xc0) != 0x80)
            {
                goto utf16_end;
            }
            code = (code << 6) | (next & 0x3f);
        }

        if (code < 0xd800 || code >= 0xe000)
        {
            if (available < 1) goto utf16_end;
            utf16[count++] = (uint16_t)code;
            available--;
        }
        else // surrogate pair
        {
            if (available < 2) goto utf16_end;
            code -= 0x10000;
            utf16[count++] = 0xd800 | (code >> 10);
            utf16[count++] = 0xdc00 | (code & 0x3ff);
            available -= 2;
        }
    }

utf16_end:
    utf16[count]=0;
    return count;
}

static int convert_from_utf16(const uint16_t* utf16, char* utf8, uint32_t size)
{
    int count = 0;
    while (*utf16)
    {
        uint32_t code;
        uint16_t ch = *utf16++;
        if (ch < 0xd800 || ch >= 0xe000)
        {
            code = ch;
        }
        else // surrogate pair
        {
            uint16_t ch2 = *utf16++;
            if (ch < 0xdc00 || ch > 0xe000 || ch2 < 0xd800 || ch2 > 0xdc00)
            {
                goto utf8_end;
            }
            code = 0x10000 + ((ch & 0x03FF) << 10) + (ch2 & 0x03FF);
        }

        if (code < 0x80)
        {
            if (size < 1) goto utf8_end;
            utf8[count++] = (char)code;
            size--;
        }
        else if (code < 0x800)
        {
            if (size < 2) goto utf8_end;
            utf8[count++] = (char)(0xc0 | (code >> 6));
            utf8[count++] = (char)(0x80 | (code & 0x3f));
            size -= 2;
        }
        else if (code < 0x10000)
        {
            if (size < 3) goto utf8_end;
            utf8[count++] = (char)(0xe0 | (code >> 12));
            utf8[count++] = (char)(0x80 | ((code >> 6) & 0x3f));
            utf8[count++] = (char)(0x80 | (code & 0x3f));
            size -= 3;
        }
        else
        {
            if (size < 4) goto utf8_end;
            utf8[count++] = (char)(0xf0 | (code >> 18));
            utf8[count++] = (char)(0x80 | ((code >> 12) & 0x3f));
            utf8[count++] = (char)(0x80 | ((code >> 6) & 0x3f));
            utf8[count++] = (char)(0x80 | (code & 0x3f));
            size -= 4;
        }
    }

utf8_end:
    utf8[count]=0;
    return count;
}

int osk_dialog_get_text(const char* title, char* text, uint32_t size)
{
    int done;
    SceUtilityOskData data;
    SceUtilityOskParams params;
    uint16_t intext[PSP_UTILITY_OSK_MAX_TEXT_LENGTH];
    uint16_t outtext[PSP_UTILITY_OSK_MAX_TEXT_LENGTH];
    uint16_t desc[PSP_UTILITY_OSK_MAX_TEXT_LENGTH];

    memset(&intext, 0, sizeof(intext));
    memset(&outtext, 0, sizeof(outtext));
    memset(&desc, 0, sizeof(desc));

    convert_to_utf16(title, desc, countof(desc) - 1);
    convert_to_utf16(text, intext, countof(intext) - 1);

    memset(&data, 0, sizeof(SceUtilityOskData));
    data.language = PSP_UTILITY_OSK_LANGUAGE_DEFAULT; // Use system default for text input
    data.lines = 1;
    data.unk_24 = 1;
    data.inputtype = PSP_UTILITY_OSK_INPUTTYPE_ALL; // Allow all input types
    data.desc = desc;
    data.intext = intext;
    data.outtextlength = PSP_UTILITY_OSK_MAX_TEXT_LENGTH;
    data.outtextlimit = size; // Limit input to 32 characters
    data.outtext = outtext;

    memset(&params, 0, sizeof(params));
    ConfigureDialog(&params.base, sizeof(params));
    params.datacount = 1;
    params.data = &data;

    if (sceUtilityOskInitStart(&params) < 0)
        return 0;

    do {
        drawDialogBackground();

        done = sceUtilityOskGetStatus();
        switch(done)
        {
            case PSP_UTILITY_DIALOG_VISIBLE:
                sceUtilityOskUpdate(1);
                break;
            
            case PSP_UTILITY_DIALOG_QUIT:
                sceUtilityOskShutdownStart();
                break;
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    } while (done != PSP_UTILITY_DIALOG_NONE);

    if (data.result == PSP_UTILITY_OSK_RESULT_CANCELLED)
        return 0;

    return (convert_from_utf16(data.outtext, text, size - 1));
}

int psp_DisplayNetDialog(void)
{
    int ret = 0, done = 0;
    pspUtilityNetconfData data;
    struct pspUtilityNetconfAdhoc adhocparam;

    memset(&adhocparam, 0, sizeof(adhocparam));
    memset(&data, 0, sizeof(pspUtilityNetconfData));

    ConfigureDialog(&data.base, sizeof(pspUtilityNetconfData));
    data.action = PSP_NETCONF_ACTION_CONNECTAP;
    data.hotspot = 0;
    data.adhocparam = &adhocparam;

    if ((ret = sceUtilityNetconfInitStart(&data)) < 0) {
        LOG("sceUtilityNetconfInitStart() failed: 0x%08x", ret);
        return 0;
    }

    do
    {
        drawDialogBackground();

        done = sceUtilityNetconfGetStatus();
        switch(done) {
            case PSP_UTILITY_DIALOG_VISIBLE:
                if ((ret = sceUtilityNetconfUpdate(1)) < 0) {
                    LOG("sceUtilityNetconfUpdate() failed: 0x%08x", ret);
                }
                break;

            case PSP_UTILITY_DIALOG_QUIT:
                if ((ret = sceUtilityNetconfShutdownStart()) < 0) {
                    LOG("sceUtilityNetconfShutdownStart() failed: 0x%08x", ret);
                }
                break;
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    } while(done != PSP_UTILITY_DIALOG_NONE);

    done = PSP_NET_APCTL_STATE_DISCONNECTED;
    if ((ret = sceNetApctlGetState(&done)) < 0) {
        LOG("sceNetApctlGetState() failed: 0x%08x", ret);
        return 0;
    }

    return (done == PSP_NET_APCTL_STATE_GOT_IP);
}

#define DIALOG_WINDOW_WIDTH     (420)
#define DIALOG_WINDOW_HEIGHT    (230)

// A list of options to pick from, drawn by the app (the system dialogs have
// none). Up/Down move, Cross picks, Circle cancels. Returns the option's
// index, or -1 if cancelled. `options` ends with NULL (fits about 9).
int show_multi_dialog(const char** options, const char* msg)
{
    SDL_Rect rect = {
        (SCREEN_WIDTH - DIALOG_WINDOW_WIDTH)/2,
        (SCREEN_HEIGHT - DIALOG_WINDOW_HEIGHT)/2,
        DIALOG_WINDOW_WIDTH,
        DIALOG_WINDOW_HEIGHT };
    int sel = 0;

    do {
        SDL_RenderClear(renderer);
        DrawBackgroundTexture(0, 0xFF);

        SDL_SetRenderDrawColor(renderer, 0xA0, 0xA0, 0xA0, SDL_ALPHA_OPAQUE);
        SDL_RenderFillRect(renderer, &rect);
        DrawTexture(&menu_textures[help_png_index], rect.x + 2, rect.y + 2, 0, rect.w - 4, rect.h - 4, 0xFFFFFF00 | 0xFF);

        SetFontSize(APP_FONT_SIZE_DESCRIPTION);
        SetFontColor(0xFFFFFF00 | 0xFF, 0);
        SetFontAlign(FONT_ALIGN_SCREEN_CENTER);
        DrawString(0, rect.y + 10, msg);

        for (int i = 0; options[i] != NULL; i++)
        {
            if (sel == i)
                DrawTexture(&menu_textures[mark_line_png_index], rect.x, rect.y + 34 + (i*18), 0, rect.w, menu_textures[mark_line_png_index].height, 0xFFFFFF00 | 0xFF);

            DrawString(0, rect.y + 34 + (i*18), options[i]);
        }

        DrawFormatString(0, rect.y + rect.h - 24, "%c %s   %c %s", CHAR_BTN_X, _("OK"), CHAR_BTN_O, _("Cancel"));
        SetFontAlign(FONT_ALIGN_LEFT);
        SDL_RenderPresent(renderer);

        pspPadUpdate();
        if (pspPadGetButtonPressed(PSP_CTRL_CIRCLE))
            return (-1);

        if (pspPadGetButtonPressed(PSP_CTRL_UP) && sel > 0)
            sel--;

        if (pspPadGetButtonPressed(PSP_CTRL_DOWN) && options[sel+1] != NULL)
            sel++;

    } while (!pspPadGetButtonPressed(PSP_CTRL_CROSS));

    return (sel);
}
