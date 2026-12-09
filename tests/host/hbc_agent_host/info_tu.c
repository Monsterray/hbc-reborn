/* sdk/hbc_agent/info.c (DEV > Info, HBCH) on the PC, against the libogc
 * stub, and its scenarios (ogc_test.c runs them). Its two entry points are
 * renamed, so overlay.c's scenarios keep ogc_stub.c's stand-ins. */

#include "ogc_host.h"

#define agent_info_gather info_gather
#define agent_info_json info_json
#include "../../../sdk/hbc_agent/info.c"

static const char *value(const ov_page *pg, const char *label) {
	int i;

	for (i = 0; i < pg->count; ++i)
		if (!strcmp(pg->row[i].label, label))
			return pg->row[i].value;
	return "(no row)";
}

/* The System page's Console and Wii Menu rows for each Wii Menu version and
 * HW_CHIPREVID answer: "CONSOLE vwii menu | console | menu row". */
void test_console(void) {
	static const u16 menus[] = { 0, 481, 512, 513, 514, 518, 607, 608, 609, 610, 611, 4609, 4610 };
	static ov_page pages[OV_INFO_PAGES];
	int v, m;

	strcpy(stub.model, "RVL-001(USA)");
	for (v = 0; v < 2; ++v)
		for (m = 0; m < (int) (sizeof(menus) / sizeof(menus[0])); ++m) {
			stub.vwii = v;
			stub.menu = menus[m];
			CHECK(info_gather(pages, NULL, 1 << OV_INFO_SYSTEM), "gathered");
			printf("CONSOLE %d %u | %s | %s\n", v, menus[m], value(&pages[OV_INFO_SYSTEM], "Console"),
				   value(&pages[OV_INFO_SYSTEM], "Wii Menu"));
		}
}

/* HBCH (agent_info_json) of every page, in every buffer size from 1 byte to
 * past the whole reply: "JSON size text", as test_status does for HBCS. */
void test_info(void) {
	static char buf[8192 + 16];
	int size, full, n, past = -1, len = -1;

	strcpy(stub.model, "RVL-001(\"x\\)");   /* a quote and a backslash to escape */
	stub.menu = 513;
	full = info_json(buf, 8192, 0);
	CHECK(full > 0 && full < 8192 - AGENT_JSON_TAIL, "the whole reply fits 8 KiB (%d bytes)", full);
	for (size = 1; size <= full + 2 + AGENT_JSON_TAIL; ++size) {
		memset(buf, 0x55, sizeof(buf));
		n = info_json(buf, size, 0);
		if (past < 0 && (buf[size] != 0x55 || buf[size + 15] != 0x55))
			past = size;
		if (len < 0 && (n < 0 || n >= size || (int) strlen(buf) != n))
			len = size;
		printf("JSON %d %s\n", size, buf);
	}
	CHECK(past < 0, "no size writes past its buffer (first: %d)", past);
	CHECK(len < 0, "every size answers its text's length, below the size (first wrong: %d)", len);
}
