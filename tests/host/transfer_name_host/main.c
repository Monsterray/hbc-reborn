// The transfer label selector HBC and the in-app agent use
// (channel/channelapp/source/devfile_name.h) on a PC, for
// tests/host/test_transfer_name.py. Exits 0 when every check holds.

#include <assert.h>
#include "devfile_name.h"

int main(void)
{
	const char *cases[][2] = {
		{"sd:/apps/ridgerac/boot.dol", "ridgerac/boot.dol"},
		{"usb:/apps/another/boot.dol", "another/boot.dol"},
		{"usb2:/apps/ridgerac/data/course.bin", "ridgerac/data/course.bin"},
		{"carda:/apps/test/boot.elf", "test/boot.elf"},
		{"cardb:/apps/test/save.dat", "test/save.dat"},
		{"sd:/apps/caf\xc3\xa9/boot.dol", "caf\xc3\xa9/boot.dol"},
		{"sd:/save.dat", "save.dat"},
		{"sd:/saves/game/save.dat", "game/save.dat"},
		{"sd:/roms/mpr-19664.07", "roms/mpr-19664.07"},
		{"sd:/other/apps/test/boot.dol", "test/boot.dol"},
		{"sd:/apps-old/test/boot.dol", "test/boot.dol"},
		{"game/save.dat", "game/save.dat"},
		{"sd:/Apps/Test/boot.dol", "Test/boot.dol"},
		{"sd:/APPS/test/boot.dol", "test/boot.dol"},
		{"sd:/apps/", ""},
		{"sd:/apps/boot.dol", "boot.dol"},
		{"boot.dol", "boot.dol"},
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
		assert(!strcmp(devfile_display_name(cases[i][0]), cases[i][1]));

	// A maximum-length valid path keeps its app prefix and file suffix;
	// the UI can scroll the entire label instead of cutting it to 47 bytes.
	char path[DEVFILE_PATH_MAX];
	memcpy(path, "sd:/apps/", 9);
	memset(path + 9, 'a', sizeof(path) - 9);
	memcpy(path + sizeof(path) - 10, "/boot.dol", 10);
	const char *name = devfile_display_name(path);
	assert(name == path + 9);
	assert(strlen(name) == sizeof(path) - 10);
	assert(!strcmp(name + strlen(name) - 9, "/boot.dol"));
	return 0;
}
