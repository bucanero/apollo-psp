/*
*   LAN save sharing: host and client
*
*   Host: serves this system's saves to other Apollo apps on the LAN, in the
*   Online DB layout they already read:
*
*     /db/<PLAT>/games.txt              TITLEID=Game name
*     /db/<PLAT>/<TITLEID>/saves.txt    <n>.zip=[folder] Save name (where)
*     /db/<PLAT>/<TITLEID>/<n>.zip      the save, zipped on request
*     /db/<PLAT>/<TITLEID>/icon0.png    the title's icon (ICON0.PNG too)
*
*   PLAT is PSP or PS1, in the official Online DB's formats: a PSP save is its
*   save folder zipped, a PS1 save a zipped .PSV. The saves offered are the PSP
*   saves in PSP/SAVEDATA and APOLLO/SAVEDATA, and the PS1 saves inside the
*   virtual memory cards: the PS1 Classics' SCEVMC0/1.VMP, and the cards in
*   PS1/VMC, on the Memory Stick and the PSP Go's internal storage. Each
*   download is zipped and sent from memory; the PS1 card reader is used by one
*   request at a time.
*
*   The host also answers LAN discovery probes (UDP port 8099) while it runs,
*   with the system's nickname.
*
*   Client: finds the hosts on the LAN, and points the save database menu at
*   the one the user picks (lan_db_url) until they leave it.
*/

#define _GNU_SOURCE     // asprintf()
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <pthread.h>
#include <mini18n.h>
#include <dbglogger.h>
#include <dbglogger_web.h>

#include "saves.h"
#include "common.h"
#include "settings.h"
#include "types.h"
#include "ps1card.h"
#include "svpng.h"
#include <lan_discovery.h>
#include "lan_host.h"

#define LAN_HOST_ZIP        APOLLO_LOCAL_CACHE "lanhost%d.zip"     // one per download (see export_save)
#define LAN_HOST_PNG        APOLLO_LOCAL_CACHE "lanhost.png"

// Apollo's discovery protocol (dbglogger's lan_discovery.h), set before every
// use: UDP port 8099 (not 987: the PS4 system uses it for Remote Play discovery)
#define APOLLO_DISCOVER_PORT    8099
#define APOLLO_DISCOVER_PROBE   "APOLLO? 1 "
#define APOLLO_DISCOVER_REPLY   "APOLLO! 1 "

static void apollo_discover_setup(void)
{
	lan_disc_setup(APOLLO_DISCOVER_PORT, APOLLO_DISCOVER_PROBE, APOLLO_DISCOVER_REPLY);
}

enum { HOST_PSP, HOST_PS1, HOST_PLAT_COUNT };

static const char* plat_names[HOST_PLAT_COUNT] = { "PSP", "PS1" };

// Storage devices searched for saves (ef0: is the PSP Go's internal storage:
// only on a PSP Go, see build_index)
static const char* host_devs[] = { "ms0", "ef0" };

typedef struct
{
	int plat;           // HOST_PSP: a save folder; HOST_PS1: a save in a virtual card
	char key[24];       // title ID, safe for a URL path
	char* name;         // save name
	char* dir_name;     // save folder (PSP), save name on the card (PS1)
	char* path;         // save folder, or card image
	char* where;        // where it is, for saves.txt
	int slot;           // PS1 card slot
} host_save_t;

static struct
{
	host_save_t* saves;
	int count, alloc;
	int per_plat[HOST_PLAT_COUNT];

	pthread_mutex_t lock;
	int zip_id;         // the last download's zip file number

	volatile int disc_run;
	pthread_t disc_tid;
	char disc_info[LAN_DISC_INFO_LEN];
} host;

char lan_db_url[256];
int lan_connect_request;

/* --- index --------------------------------------------------------------- */

static void make_key(char* out, size_t len, const char* title_id)
{
	size_t i = 0;

	if (!title_id || !title_id[0])
		title_id = "UNKNOWN";

	for (; *title_id && i + 1 < len; title_id++)
		out[i++] = (isalnum((uint8_t)*title_id) || *title_id == '-' || *title_id == '_') ? *title_id : '_';
	out[i] = 0;
}

static void add_save(int plat, const save_entry_t* item, const char* path, const char* where, int slot)
{
	host_save_t* s;

	if (host.count == host.alloc)
	{
		int n = host.alloc ? host.alloc * 2 : 64;
		host_save_t* p = realloc(host.saves, n * sizeof(host_save_t));

		if (!p)
			return;
		host.saves = p;
		host.alloc = n;
	}

	s = &host.saves[host.count++];
	memset(s, 0, sizeof(*s));
	s->plat = plat;
	make_key(s->key, sizeof(s->key), item->title_id);
	s->name = strdup(item->name ? item->name : "");
	s->dir_name = strdup(item->dir_name ? item->dir_name : "");
	s->path = strdup(path);
	s->where = strdup(where);
	s->slot = slot;
	host.per_plat[plat]++;

	// PSP save titles can have a line break
	for (char* c = s->name; *c; c++)
		if (*c == '\r' || *c == '\n')
			*c = ' ';
}

// The folder a save folder is in: "ms0:/PSP/SAVEDATA/ULUS10041DATA/" -> "ms0:/PSP/SAVEDATA"
static void parent_dir(char* out, size_t len, const char* path)
{
	char* p;

	snprintf(out, len, "%s", path);
	if ((p = strrchr(out, '/')) != NULL && p[1] == 0)
		*p = 0;
	if ((p = strrchr(out, '/')) != NULL)
		*p = 0;
}

// Where a card's saves come from: "<dev>: <folder>/<card file>". The file name
// alone repeats (SCEVMC0.VMP in every PS1 Classics save).
static void card_label(char* out, size_t len, const char* dev, const char* path)
{
	const char *file = strrchr(path, '/'), *dir = file;

	if (!file)
	{
		snprintf(out, len, "%s: %s", dev, path);
		return;
	}

	while (dir > path && dir[-1] != '/')
		dir--;

	snprintf(out, len, "%s: %s", dev, (dir > path) ? dir : file + 1);
}

// Adds the PS1 saves inside a virtual memory card image
static void index_card(const char* path, const char* dev)
{
	char label[128];
	list_t* list;
	list_node_t* node;
	save_entry_t* item;

	LOG("[LAN host] reading card %s", path);
	if ((list = ReadVmcList(path)) == NULL)
		return;

	card_label(label, sizeof(label), dev, path);
	for (node = list_head(list); (item = list_get(node)); node = list_next(node))
		if (item->type == FILE_TYPE_PS1)
			add_save(HOST_PS1, item, path, label, item->blocks);

	UnloadGameList(list);
}

// Adds a save list (PSP/SAVEDATA's, or the backup storage's)
static void index_list(list_t* list, const char* dev)
{
	char where[256];
	list_node_t* node;
	save_entry_t* item;

	if (!list)
		return;

	for (node = list_head(list); (item = list_get(node)); node = list_next(node))
	{
		// a PS1 Classics save folder holds its cards (listed after it as FILE_TYPE_VMC)
		if (item->type == FILE_TYPE_PSP && (item->flags & SAVE_FLAG_PSP))
		{
			parent_dir(where, sizeof(where), item->path);
			add_save(HOST_PSP, item, item->path, where, 0);
		}
		else if (item->type == FILE_TYPE_VMC && (item->flags & SAVE_FLAG_PS1))
			index_card(item->path, dev);
	}

	UnloadGameList(list);
}

static void free_index(void)
{
	for (int i = 0; i < host.count; i++)
	{
		free(host.saves[i].name);
		free(host.saves[i].dir_name);
		free(host.saves[i].path);
		free(host.saves[i].where);
	}

	free(host.saves);
	host.saves = NULL;
	host.count = host.alloc = 0;
	memset(host.per_plat, 0, sizeof(host.per_plat));
}

static void build_index(void)
{
	char path[64];

	free_index();

	for (int i = 0; i < (int) countof(host_devs); i++)
	{
		// other models have no ef0:, and opening a path on it there stops the app
		if (strcmp(host_devs[i], "ef0") == 0 && !is_psp_go())
			continue;

		// PSP/SAVEDATA: the system's saves
		snprintf(path, sizeof(path), PSP_SAVES_PATH_HDD, host_devs[i]);
		if (dir_exists(path) == SUCCESS)
			index_list(ReadUserList(path), host_devs[i]);

		// the backup storage: APOLLO/SAVEDATA and PS1/VMC
		snprintf(path, sizeof(path), USB_PATH, host_devs[i]);
		if (dir_exists(path) == SUCCESS)
			index_list(ReadUsbList(path), host_devs[i]);
	}

	LOG("[LAN host] %d saves: PSP %d, PS1 %d", host.count, host.per_plat[HOST_PSP], host.per_plat[HOST_PS1]);
}

/* --- exports ------------------------------------------------------------- */

// The .PSV name saveSingleSave() gives a PS1 save (as the FTP upload does)
static void psv_filename(char* psv, size_t len, const char* path, const char* dir_name)
{
	char hex[4];

	snprintf(psv, len, "%s%.12s", path, dir_name);
	for (const char* ch = dir_name + ((strlen(dir_name) > 12) ? 12 : strlen(dir_name)); *ch; ch++)
	{
		snprintf(hex, sizeof(hex), "%02X", (uint8_t) *ch);
		strncat(psv, hex, len - strlen(psv) - 1);
	}
	strncat(psv, ".PSV", len - strlen(psv) - 1);
}

// The save zipped as the official Online DB has it, in a new file in the
// cache (as the save web server does: the server sends the file, and
// lan_host_stop() deletes them). Returns the file's malloc'd path, or NULL.
static char* export_save(const host_save_t* s)
{
	char tmp[256];
	char* zip;
	int ok = 0;

	pthread_mutex_lock(&host.lock);

	if (asprintf(&zip, LAN_HOST_ZIP, ++host.zip_id) < 0)
	{
		pthread_mutex_unlock(&host.lock);
		return NULL;
	}

	if (s->plat == HOST_PSP)
	{
		// the zip holds the save folder
		parent_dir(tmp, sizeof(tmp), s->path);
		ok = zip_directory(tmp, s->path, zip);
	}
	else
	{
		psv_filename(tmp, sizeof(tmp), APOLLO_LOCAL_CACHE, s->dir_name);
		unlink_secure(tmp);
		if (!openMemoryCard(s->path, 0))
			LOG("[LAN host] can't open card %s", s->path);
		else if (!saveSingleSave(APOLLO_LOCAL_CACHE, s->slot, PS1SAVE_PSV))
			LOG("[LAN host] can't export slot %d to %s", s->slot, tmp);
		else
			ok = zip_file(tmp, zip);
		unlink_secure(tmp);
	}

	pthread_mutex_unlock(&host.lock);

	if (!ok || file_exists(zip) != SUCCESS)
	{
		LOG("[LAN host] error zipping %s save '%s'", plat_names[s->plat], s->dir_name);
		unlink_secure(zip);
		free(zip);
		return NULL;
	}

	return zip;
}

// A save's icon as a malloc'd PNG (PSP: ICON0.PNG, PS1: the 16x16 card icon), or NULL
static uint8_t* export_icon(const host_save_t* s, size_t* size)
{
	char path[256];
	uint8_t* png = NULL;

	if (s->plat == HOST_PSP)
	{
		snprintf(path, sizeof(path), "%sICON0.PNG", s->path);
		return (read_buffer(path, &png, size) == SUCCESS) ? png : NULL;
	}

	pthread_mutex_lock(&host.lock);
	if (openMemoryCard(s->path, 0))
	{
		uint8_t* rgba = getIconRGBA(s->slot, 0);
		FILE* fp;

		if (rgba && (fp = fopen(LAN_HOST_PNG, "wb")) != NULL)
		{
			svpng(fp, 16, 16, rgba, 1);
			fclose(fp);

			if (read_buffer(LAN_HOST_PNG, &png, size) != SUCCESS)
				png = NULL;
			unlink_secure(LAN_HOST_PNG);
		}
		free(rgba);
	}
	pthread_mutex_unlock(&host.lock);

	return png;
}

/* --- web ----------------------------------------------------------------- */

static int text_reply(web_response_t* out, char* buf, size_t len, const char* type)
{
	if (!buf)
		buf = strdup("");
	if (!buf)
		return 0;

	out->data = buf;
	out->size = len;
	strncpy(out->type, type, sizeof(out->type) - 1);
	return 1;
}

static int find_plat(const char* name, size_t len)
{
	for (int i = 0; i < HOST_PLAT_COUNT; i++)
		if (strlen(plat_names[i]) == len && strncmp(plat_names[i], name, len) == 0)
			return i;

	return -1;
}

// "/db/" page: what's shared, for a web browser
static int index_page(web_response_t* out)
{
	char* buf = NULL;
	size_t len = 0;

	web_printf(&buf, &len, "<html><head><meta charset=\"UTF-8\"><title>Apollo LAN host</title></head>"
		"<body style=\"font-family: sans-serif\"><h1>Apollo Save Tool - PSP</h1>"
		"<p>Set another Apollo app's Online DB URL to this page's address to browse these saves.</p><ul>");

	for (int p = 0; p < HOST_PLAT_COUNT; p++)
		web_printf(&buf, &len, "<li><a href=\"/db/%s/games.txt\">%s</a>: %d saves</li>", plat_names[p], plat_names[p], host.per_plat[p]);

	web_printf(&buf, &len, "</ul></body></html>");
	return text_reply(out, buf, len, ".html");
}

static int games_txt(int plat, web_response_t* out)
{
	char* buf = NULL;
	size_t len = 0;

	for (int i = 0; i < host.count; i++)
	{
		int seen = 0;

		if (host.saves[i].plat != plat)
			continue;

		// one line per title, named after its first save
		for (int j = 0; j < i && !seen; j++)
			seen = (host.saves[j].plat == plat && strcmp(host.saves[j].key, host.saves[i].key) == 0);

		if (!seen)
			web_printf(&buf, &len, "%s=%s\r\n", host.saves[i].key, host.saves[i].name);
	}

	return text_reply(out, buf, len, ".txt");
}

static int saves_txt(int plat, const char* key, web_response_t* out)
{
	char* buf = NULL;
	size_t len = 0;

	for (int i = 0; i < host.count; i++)
	{
		const host_save_t* s = &host.saves[i];

		if (s->plat == plat && strcmp(s->key, key) == 0)
			web_printf(&buf, &len, "%d.zip=[%s] %s (%s)\r\n", i, s->dir_name, s->name, s->where);
	}

	return buf ? text_reply(out, buf, len, ".txt") : 0;
}

static int lan_host_handler(web_request_t* req, web_response_t* out, void* usr_data)
{
	const char *res = req->resource, *p, *q;
	char key[24], file[32];
	int plat;

	(void) usr_data;

	if (strcmp(res, "/") == 0 || strcmp(res, "/db") == 0 || strcmp(res, "/db/") == 0)
		return index_page(out);

	if (strncmp(res, "/db/", 4) != 0)
		return 0;

	// /db/<PLAT>/...
	p = res + 4;
	if ((q = strchr(p, '/')) == NULL || (plat = find_plat(p, q - p)) < 0)
		return 0;

	p = q + 1;
	if (strcmp(p, "games.txt") == 0)
		return games_txt(plat, out);

	// <TITLEID>/<file>
	if ((q = strchr(p, '/')) == NULL || (size_t)(q - p) >= sizeof(key) || strchr(q + 1, '/'))
		return 0;

	snprintf(key, sizeof(key), "%.*s", (int)(q - p), p);
	snprintf(file, sizeof(file), "%s", q + 1);

	if (strcmp(file, "saves.txt") == 0)
		return saves_txt(plat, key, out);

	// the title's icon, from its first save that has one (the PSP app asks
	// for ICON0.PNG for PSP titles, icon0.png for PS1 ones)
	if (strcasecmp(file, "icon0.png") == 0)
	{
		for (int i = 0; i < host.count; i++)
		{
			size_t size;
			uint8_t* png;

			if (host.saves[i].plat != plat || strcmp(host.saves[i].key, key) != 0)
				continue;

			if ((png = export_icon(&host.saves[i], &size)) != NULL)
				return text_reply(out, (char*) png, size, ".png");
		}

		return 0;
	}

	// <n>.zip
	{
		char* end;
		long n = strtol(file, &end, 10);

		if (end == file || strcmp(end, ".zip") != 0 || n < 0 || n >= host.count ||
			host.saves[n].plat != plat || strcmp(host.saves[n].key, key) != 0)
			return 0;

		LOG("[LAN host] sending %s save '%s'", plat_names[plat], host.saves[n].dir_name);

		// a file response: the server sends the file and frees the path
		out->data = export_save(&host.saves[n]);
		return (out->data != NULL);
	}
}

/* --- discovery ----------------------------------------------------------- */

static void* discovery_thread(void* arg)
{
	int fd = lan_disc_responder_open();

	(void) arg;
	if (fd < 0)
	{
		LOG("[LAN host] discovery: can't bind UDP port %d", lan_disc_port());
		return NULL;
	}

	LOG("[LAN host] discovery: answering on UDP port %d", lan_disc_port());
	while (host.disc_run)
		if (lan_disc_responder_poll(fd, host.disc_info, 250) > 0)
			LOG("[LAN host] discovery: answered a probe");

	lan_disc_responder_close(fd);
	return NULL;
}

// What discovery replies say about this host. name= goes last (it may have
// spaces), and only when there is one.
static void make_disc_info(const char* sys_name)
{
	char offers[16] = "";
	size_t n;

	for (int p = 0; p < HOST_PLAT_COUNT; p++)
	{
		if (!host.per_plat[p])
			continue;
		if (offers[0])
			strcat(offers, ",");
		strcat(offers, plat_names[p]);
	}

	n = snprintf(host.disc_info, sizeof(host.disc_info), "plat=PSP port=%d db=/db/ app=" APOLLO_VERSION " offers=%s",
		LAN_HOST_PORT, offers[0] ? offers : "-");

	if (sys_name && sys_name[0] && n < sizeof(host.disc_info))
		snprintf(host.disc_info + n, sizeof(host.disc_info) - n, " name=%s", sys_name);
}

/* --- host start / stop --------------------------------------------------- */

int lan_host_start(const char* sys_name)
{
	build_index();

	pthread_mutex_init(&host.lock, NULL);
	host.zip_id = 0;

	if (!web_server_start(LAN_HOST_PORT, lan_host_handler, NULL))
	{
		pthread_mutex_destroy(&host.lock);
		free_index();
		return 0;
	}

	make_disc_info(sys_name);
	apollo_discover_setup();
	host.disc_run = 1;
	{
		// a small stack: thread stacks come from the little memory the heap leaves
		pthread_attr_t attr;
		int ret;

		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 32 * 1024);
		ret = pthread_create(&host.disc_tid, &attr, discovery_thread, NULL);
		pthread_attr_destroy(&attr);

		if (ret != 0)
			host.disc_run = 0;
	}
	if (!host.disc_run)
	{
		LOG("[LAN host] discovery thread not started: manual IP only");
		host.disc_run = 0;
	}

	return 1;
}

void lan_host_stop(void)
{
	if (host.disc_run)
	{
		host.disc_run = 0;
		pthread_join(host.disc_tid, NULL);
	}

	web_server_stop();
	pthread_mutex_destroy(&host.lock);

	// the downloads' zip files (the server is stopped: none is being sent)
	for (int i = 1; i <= host.zip_id; i++)
	{
		char zip[64];

		snprintf(zip, sizeof(zip), LAN_HOST_ZIP, i);
		unlink_secure(zip);
	}
	host.zip_id = 0;

	free_index();
}

int lan_host_count(int* psp, int* ps1)
{
	if (psp) *psp = host.per_plat[HOST_PSP];
	if (ps1) *ps1 = host.per_plat[HOST_PS1];

	return host.count;
}

/* --- client -------------------------------------------------------------- */

int lan_find_hosts(const char* sys_name, lan_disc_host_t* hosts, int max_hosts)
{
	char ip[16] = "", mask[16] = "", info[LAN_DISC_INFO_LEN];
	size_t n;

	if (!network_get_ip(ip, sizeof(ip)))
		return -1;
	network_get_netmask(mask, sizeof(mask));

	n = snprintf(info, sizeof(info), "plat=PSP app=" APOLLO_VERSION " wants=PSP,PS1");
	if (sys_name && sys_name[0] && n < sizeof(info))
		snprintf(info + n, sizeof(info) - n, " name=%s", sys_name);

	LOG("[LAN client] searching from %s/%s", ip, mask);
	apollo_discover_setup();
	return lan_disc_search(info, ip, mask[0] ? mask : NULL, 3000, 1000, hosts, max_hosts);
}

int lan_host_url(const lan_disc_host_t* h, char* url, size_t len)
{
	char port[8] = "8080", db[64] = "/db/";

	lan_disc_get_field(h->info, "port", port, sizeof(port));
	lan_disc_get_field(h->info, "db", db, sizeof(db));

	return snprintf(url, len, "http://%s:%s%s%s", h->ip, port, (db[0] == '/') ? "" : "/", db) < (int) len;
}

int lan_local_ip(char* ip, size_t len)
{
	return network_get_ip(ip, len);
}

int lan_host_url_ip(const char* ip, char* url, size_t len)
{
	unsigned int a, b, c, d;
	char extra;

	// four numbers, nothing after them but spaces
	if (sscanf(ip, "%u.%u.%u.%u %c", &a, &b, &c, &d, &extra) != 4 || a > 255 || b > 255 || c > 255 || d > 255)
		return 0;

	return snprintf(url, len, "http://%u.%u.%u.%u:%d/db/", a, b, c, d, LAN_HOST_PORT) < (int) len;
}
