/*
SDLPoP, a port/conversion of the DOS game Prince of Persia.
Copyright (C) 2013-2025  Dávid Nagy

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.

The authors of this program may be contacted at https://forum.princed.org
*/

#include "common.h"

// SDL 3.4.0 added SDL_LoadPNG/SDL_SavePNG to core SDL3; use them when available,
// otherwise fall back to stb_image (SDL3_image was too slow at batch PNG loads).
#if !SDL_VERSION_ATLEAST(3, 4, 0)
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop
#endif

#include <time.h>
#include <errno.h>
#include <limits.h>

#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#else
#include "dirent.h"
#endif

#ifdef __amigaos4__
#include <workbench/startup.h>
#include <proto/dos.h>
#endif

// Most functions in this file are different from those in the original game.

void sdlperror(const char* header) {
	const char* error = SDL_GetError();
	printf("%s: %s\n", header, error);
	//quit(1);
}

char exe_dir[POP_MAX_PATH] = ".";
bool found_exe_dir = false;
#if ! (defined WIN32 || _WIN32 || WIN64 || _WIN64)
char home_dir[POP_MAX_PATH];
bool found_home_dir = false;
char share_dir[POP_MAX_PATH];
bool found_share_dir = false;
#endif

void find_exe_dir(void) {
	if (found_exe_dir) return;
#ifdef __amigaos4__
	if(g_argc == 0) { // from Workbench
		struct WBStartup* WBenchMsg = (struct WBStartup*)g_argv;
		NameFromLock( WBenchMsg->sm_ArgList->wa_Lock, exe_dir, sizeof(exe_dir) );
	} else { // from Shell/CLI
		NameFromLock( GetProgramDir(), exe_dir, sizeof(exe_dir) );
	}
#else
	snprintf_check(exe_dir, sizeof(exe_dir), "%s", g_argv[0]);
	char* last_slash = NULL;
	char* pos = exe_dir;
	for (char c = *pos; c != '\0'; ++pos, c = *pos) {
		if (c == '/' || c == '\\') {
			last_slash = pos;
		}
	}
	if (last_slash != NULL) {
		*last_slash = '\0';
	} else {
		// Started by name (e.g. "prince" from cmd): argv[0] has no directory, so it is the current one.
		snprintf_check(exe_dir, sizeof(exe_dir), ".");
	}
#endif
	found_exe_dir = true;
}

#if ! (defined WIN32 || _WIN32 || WIN64 || _WIN64)
void find_home_dir(void) {
	if (found_home_dir) return;
	const char* home_path = getenv("HOME");
	snprintf_check(home_dir, POP_MAX_PATH - 1, "%s/.%s", home_path, POP_DIR_NAME);
	if(file_exists(home_dir))
		found_home_dir = true;
}

void find_share_dir(void) {
	if (found_share_dir) return;
	snprintf_check(share_dir, POP_MAX_PATH - 1, "%s/%s", SHARE_PATH, POP_DIR_NAME);
	if(file_exists(share_dir))
		found_share_dir = true;
}
#endif

bool file_exists(const char* filename) {
	return (access(filename, F_OK) != -1);
}

const char* find_first_file_match(char* dst, int size, char* format, const char* filename) {
	find_exe_dir();
#if defined WIN32 || _WIN32 || WIN64 || _WIN64
	snprintf_check(dst, size, format, exe_dir, filename);
#else
	find_home_dir();
	find_share_dir();
	char* dirs[3] = {home_dir, share_dir, exe_dir};
	for (int i = 0; i < 3; i++) {
		snprintf_check(dst, size, format, dirs[i], filename);
		if(file_exists(dst))
			break;
	}
#endif
	return (const char*) dst;
}

const char* locate_save_file_(const char* filename, char* dst, int size) {
	find_exe_dir();
#if defined WIN32 || _WIN32 || WIN64 || _WIN64
	snprintf_check(dst, size, "%s/%s", exe_dir, filename);
#else
	find_home_dir();
	find_share_dir();
	char* dirs[3] = {home_dir, share_dir, exe_dir};
	for (int i = 0; i < 3; i++) {
		struct stat path_stat;
		int result = stat(dirs[i], &path_stat);
		if (result == 0 && S_ISDIR(path_stat.st_mode) && access(dirs[i], W_OK) == 0) {
			snprintf_check(dst, size, "%s/%s", dirs[i], filename);
			break;
		}
	}
#endif
	return (const char*) dst;
}
const char* locate_file_(const char* filename, char* path_buffer, int buffer_size) {
	if(file_exists(filename)) {
		return filename;
	} else {
		// If failed, it may be that SDLPoP is being run from the wrong different working directory.
		// We can try to rescue the situation by loading from the directory of the executable.
		return find_first_file_match(path_buffer, buffer_size, "%s/%s", filename);
	}
}

#ifdef _WIN32
// Adapted from SDL internals. The pointers must be freed with SDL_free().
#define WIN_StringToUTF8(S) SDL_iconv_string("UTF-8", "UTF-16LE", (char *)(S), (SDL_wcslen(S)+1)*sizeof(WCHAR))
#define WIN_UTF8ToString(S) (WCHAR *)SDL_iconv_string("UTF-16LE", "UTF-8", (char *)(S), SDL_strlen(S)+1)

// This hack is needed because SDL uses UTF-8 everywhere (even in argv!), but fopen on Windows uses whatever code page is currently set.
FILE* fopen_UTF8(const char* filename_UTF8, const char* mode_UTF8) {
	WCHAR* filename_UTF16 = WIN_UTF8ToString(filename_UTF8);
	WCHAR* mode_UTF16 = WIN_UTF8ToString(mode_UTF8);
	FILE* result = _wfopen(filename_UTF16, mode_UTF16);
	SDL_free(mode_UTF16);
	SDL_free(filename_UTF16);
	return result;
}

int chdir_UTF8(const char* path_UTF8) {
	WCHAR* path_UTF16 = WIN_UTF8ToString(path_UTF8);
	int result = _wchdir(path_UTF16);
	SDL_free(path_UTF16);
	return result;
}

int mkdir_UTF8(const char* path_UTF8) {
	WCHAR* path_UTF16 = WIN_UTF8ToString(path_UTF8);
	int result = _wmkdir(path_UTF16);
	SDL_free(path_UTF16);
	return result;
}

int access_UTF8(const char* filename_UTF8, int mode) {
	WCHAR* filename_UTF16 = WIN_UTF8ToString(filename_UTF8);
	int result = _waccess(filename_UTF16, mode);
	SDL_free(filename_UTF16);
	return result;
}

int stat_UTF8(const char* filename_UTF8, struct stat* _Stat) {
	WCHAR* filename_UTF16 = WIN_UTF8ToString(filename_UTF8);
#ifdef _MSC_VER
	int result = _wstat(filename_UTF16, _Stat);
#else
	// There is a _wstat() function on Dev-C++ as well, but it expects the second argument to be a different type than stat().
	int result = wstat(filename_UTF16, _Stat);
#endif
	SDL_free(filename_UTF16);
	return result;
}

#endif //_WIN32

// OS abstraction for listing directory contents
// Directory listing using dirent.h is available using MinGW on Windows, but not using MSVC (need to use Win32 API).
// - Under GNU/Linux, etc (or if compiling with MinGW on Windows), we can use dirent.h
// - Under Windows, we'd like to directly call the Win32 API. (Note: MSVC does not include dirent.h)
// NOTE: If we are using MinGW, we'll opt to use the Win32 API as well: dirent.h would just wrap Win32 anyway!

#ifdef _WIN32
struct directory_listing_type {
	WIN32_FIND_DATAW find_data;
	HANDLE search_handle;
	char* current_filename_UTF8;
};

directory_listing_type* create_directory_listing_and_find_first_file(const char* directory, const char* extension) {
	directory_listing_type* directory_listing = calloc(1, sizeof(directory_listing_type));
	char search_pattern[POP_MAX_PATH];
	snprintf_check(search_pattern, POP_MAX_PATH, "%s/*.%s", directory, extension);
	WCHAR* search_pattern_UTF16 = WIN_UTF8ToString(search_pattern);
	directory_listing->search_handle = FindFirstFileW( search_pattern_UTF16, &directory_listing->find_data );
	SDL_free(search_pattern_UTF16);
	if (directory_listing->search_handle != INVALID_HANDLE_VALUE) {
		return directory_listing;
	} else {
		free(directory_listing);
		return NULL;
	}
}

char* get_current_filename_from_directory_listing(directory_listing_type* data) {
	SDL_free(data->current_filename_UTF8);
	data->current_filename_UTF8 = NULL;
	data->current_filename_UTF8 = WIN_StringToUTF8(data->find_data.cFileName);
	return data->current_filename_UTF8;
}

bool find_next_file(directory_listing_type* data) {
	return (bool) FindNextFileW( data->search_handle, &data->find_data );
}

void close_directory_listing(directory_listing_type* data) {
	FindClose(data->search_handle);
	SDL_free(data->current_filename_UTF8);
	data->current_filename_UTF8 = NULL;
	free(data);
}

#else // use dirent.h API for listing files

struct directory_listing_type {
	DIR* dp;
	char* found_filename;
	const char* extension;
};

directory_listing_type* create_directory_listing_and_find_first_file(const char* directory, const char* extension) {
	directory_listing_type* data = calloc(1, sizeof(directory_listing_type));
	bool ok = false;
	data->dp = opendir(directory);
	if (data->dp != NULL) {
		struct dirent* ep;
		while ((ep = readdir(data->dp))) {
			char* ext = strrchr(ep->d_name, '.');
			if (ext != NULL && strcasecmp(ext + 1, extension) == 0) {
				data->found_filename = ep->d_name;
				data->extension = extension;
				ok = true;
				break;
			}
		}
	}
	if (ok) {
		return data;
	} else {
		free(data);
		return NULL;
	}
}

char* get_current_filename_from_directory_listing(directory_listing_type* data) {
	return data->found_filename;
}

bool find_next_file(directory_listing_type* data) {
	bool ok = false;
	struct dirent* ep;
	while ((ep = readdir(data->dp))) {
		char* ext = strrchr(ep->d_name, '.');
		if (ext != NULL && strcasecmp(ext + 1, data->extension) == 0) {
			data->found_filename = ep->d_name;
			ok = true;
			break;
		}
	}
	return ok;
}

void close_directory_listing(directory_listing_type* data) {
	closedir(data->dp);
	free(data);
}

#endif //_WIN32

dat_type* dat_chain_ptr = NULL;

char last_text_input;

// seg009:000D
int read_key() {
	// stub
	int key = last_key_scancode;
	last_key_scancode = 0;
	return key;
}

// seg009:019A
void clear_kbd_buf() {
	// stub
	last_key_scancode = 0;
	last_text_input = 0;
}

// seg009:040A
word prandom(word max) {
	if (!seed_was_init) {
		// init from current time
		random_seed = (dword)time(NULL);
		seed_was_init = 1;
	}
	random_seed = random_seed * 214013 + 2531011;
	return (random_seed >> 16) % (max + 1);
}

// seg009:0467
int round_xpos_to_byte(int xpos, int round_direction) {
	// stub
	return xpos;
}

// seg009:0C7A
void quit(int exit_code) {
	restore_stuff();
	exit(exit_code);
}

// seg009:0C90
void restore_stuff() {
	free_midi_resources(); // before SDL closes the audio the MT-32 emulator plays through
	SDL_Quit();
}

// seg009:0E33
int key_test_quit() {
	word key = read_key();
	if (key == (SDL_SCANCODE_Q | WITH_CTRL)) { // Ctrl+Q

#ifdef USE_REPLAY
		if (recording) save_recorded_replay_dialog();
#endif
#ifdef USE_MENU
		if (is_menu_shown) menu_was_closed();
#endif

		quit(0);
	}
	return key;
}

// seg009:0E54
const char* check_param(const char* param) {
	// stub
	for (short arg_index = 1; arg_index < g_argc; ++arg_index) {

		char* curr_arg = g_argv[arg_index];

		// Filenames (e.g. replays) should never be a valid 'normal' param so we should skip these to prevent conflicts.
		// We can lazily distinguish filenames from non-filenames by checking whether they have a dot in them.
		// (Assumption: all relevant files, e.g. replay files, have some file extension anyway)
		if (strchr(curr_arg, '.') != NULL) {
			continue;
		}

		// List of params that expect a specifier ('sub-') arg directly after it (e.g. the mod's name, after "mod" arg)
		// Such sub-args may conflict with the normal params (so, we should 'skip over' them)
		static const char params_with_one_subparam[][16] = { "mod", "validate", /*...*/ };

		bool curr_arg_has_one_subparam = false;
		for (int i = 0; i < COUNT(params_with_one_subparam); ++i) {
			if (strncasecmp(curr_arg, params_with_one_subparam[i], strlen(params_with_one_subparam[i])) == 0) {
				curr_arg_has_one_subparam = true;
				break;
			}
		}

		if (curr_arg_has_one_subparam) {
			// Found an arg that has one sub-param, so we want to:
			// 1: skip over the next arg                (if we are NOT checking for this specific param)
			// 2: return a pointer below to the SUB-arg (if we ARE checking for this specific param)
			++arg_index;
			if (!(arg_index < g_argc)) return NULL; // not enough arguments
		}

		if (/*strnicmp*/strncasecmp(curr_arg, param, strlen(param)) == 0) {
			return g_argv[arg_index];
		}
	}
	return NULL;
}

// seg009:0EDF
int pop_wait(int timer_index, int time) {
	start_timer(timer_index, time);
	return do_wait(timer_index);
}

static FILE* open_dat_from_root_or_data_dir(const char* filename) {
	FILE* fp = NULL;
	fp = fopen(filename, "rb");

	// if failed, try if the DAT file can be opened in the data/ directory, instead of the main folder
	if (fp == NULL) {
		char data_path[POP_MAX_PATH];
		snprintf_check(data_path, sizeof(data_path), "data/%s", filename);

		if (!file_exists(data_path)) {
			find_first_file_match(data_path, sizeof(data_path), "%s/data/%s", filename);
		}

		// verify that this is a regular file and not a directory (otherwise, don't open)
		struct stat path_stat;
		stat(data_path, &path_stat);
		if (S_ISREG(path_stat.st_mode)) {
			fp = fopen(data_path, "rb");
		}
	}
	return fp;
}

// The DAT file or its extracted folder, in the mod or in the game's places, as open_dat() and its loaders find them.
bool dat_file_exists(const char* filename) {
	FILE* fp = open_dat_from_root_or_data_dir(filename);
	if (fp != NULL) {
		fclose(fp);
		return true;
	}
	char folder[POP_MAX_PATH];
	snprintf_check(folder, sizeof(folder), "%s", filename);
	size_t len = strlen(folder);
	if (len >= 4 && strcasecmp(folder + len - 4, ".DAT") == 0) {
		folder[len - 4] = '\0';
	}
	char path[POP_MAX_PATH];
	if (use_custom_levelset && !skip_mod_data_files) {
		snprintf_check(path, sizeof(path), "%s/%s", mod_data_path, filename);
		if (file_exists(path)) return true;
		snprintf_check(path, sizeof(path), "%s/data/%s", mod_data_path, folder);
		if (file_exists(locate_file(path))) return true;
	}
	snprintf_check(path, sizeof(path), "data/%s", folder);
	return file_exists(locate_file(path));
}

int showmessage(char* text, int arg_4, void* arg_0);

// seg009:0F58
dat_type* open_dat(const char* filename, int optional) {
	FILE* fp = NULL;
	bool from_mod = false;
	if (!use_custom_levelset) {
		fp = open_dat_from_root_or_data_dir(filename);
	} else {
		// Don't complain about missing data files if we are only looking in the mod folder, because they might exist in the data folder.
		// (This is possible only if open_dat() was called by load_all_sounds().)
		if (!skip_mod_data_files && skip_normal_data_files) optional = 1;

		if (!skip_mod_data_files && !(always_use_original_graphics && optional == 'G')) {
			char filename_mod[POP_MAX_PATH];
			// before checking the root directory, first try mods/MODNAME/
			snprintf_check(filename_mod, sizeof(filename_mod), "%s/%s", mod_data_path, filename);
			fp = fopen(filename_mod, "rb");
			from_mod = fp != NULL;
		}
		if (fp == NULL && !skip_normal_data_files) {
			fp = open_dat_from_root_or_data_dir(filename);
		}
	}
	dat_header_type dat_header;
	dat_table_type* dat_table = NULL;

	dat_type* pointer = (dat_type*) calloc(1, sizeof(dat_type));
	snprintf_check(pointer->filename, sizeof(pointer->filename), "%s", filename);
	pointer->from_mod = from_mod;
	pointer->next_dat = dat_chain_ptr;
	dat_chain_ptr = pointer;

	if (fp != NULL) {
		if (fread(&dat_header, 6, 1, fp) != 1)
			goto failed;
		dat_table = (dat_table_type*) malloc(SDL_Swap16LE(dat_header.table_size));
		if (dat_table == NULL ||
		        fseek(fp, SDL_Swap32LE(dat_header.table_offset), SEEK_SET) ||
		        fread(dat_table, SDL_Swap16LE(dat_header.table_size), 1, fp) != 1)
			goto failed;
		pointer->handle = fp;
		pointer->dat_table = dat_table;
	} else if (optional == 0) {
		// showmessage will crash if we call it before certain things are initialized!
		// Solution: In pop_main(), I moved the first open_dat() call after init_copyprot_dialog().
		// /*
		// There is no DAT file, verify whether the corresponding directory exists.
		char filename_no_ext[POP_MAX_PATH];
		// strip the .DAT file extension from the filename (use folders simply named TITLE, KID, VPALACE, etc.)
		strncpy(filename_no_ext, pointer->filename, sizeof(filename_no_ext));
		size_t len = strlen(filename_no_ext);
		if (len >= 5 && filename_no_ext[len - 4] == '.') {
			filename_no_ext[len - 4] = '\0'; // terminate, so ".DAT" is deleted from the filename
		}
		char foldername[POP_MAX_PATH];
		snprintf_check(foldername, sizeof(foldername), "data/%s", filename_no_ext);
		const char* data_path = locate_file(foldername);
		struct stat path_stat;
		int result = stat(data_path, &path_stat);
		if (result != 0 || !S_ISDIR(path_stat.st_mode)) {
			char error_message[256];
			snprintf_check(error_message, sizeof(error_message), "Cannot find a required data file: %s or folder: %s\nPress any key to quit.", filename, foldername);
			if (onscreen_surface_ != NULL && copyprot_dialog != NULL) { // otherwise showmessage will crash
				showmessage(error_message, 1, &key_test_quit);
				quit(1);
			}
		}
		// */
	}
out:
	// stub
	return pointer;
failed:
	perror(filename);
	if (fp)
		fclose(fp);
	if (dat_table)
		free(dat_table);
	goto out;
}

// seg009:9CAC
void set_loaded_palette(dat_pal_type* palette_ptr) {
	int dest_row, dest_index, source_row;
	for (dest_row = dest_index = source_row = 0; dest_row < 16; ++dest_row, dest_index += 0x10) {
		if (palette_ptr->row_bits & (1 << dest_row)) {
			set_pal_arr(dest_index, 16, palette_ptr->vga + source_row * 0x10);
			++source_row;
		}
	}
}

// data:3356
word chtab_palette_bits = 1;

// seg009:104E
chtab_type* load_sprites_from_file(int resource, int palette_bits, int quit_on_error) {
	//int has_palette_bits = 1;
	dat_shpl_type* shpl = (dat_shpl_type*) load_from_opendats_alloc(resource, "pal", NULL, NULL);
	if (shpl == NULL) {
		printf("Can't load sprites from resource %d.\n", resource);
		if (quit_on_error) {
			char error_message[256];
			// Unfortunately we don't know at this point which data file is missing. So we use the name of the last opened DAT file.
			// It's also possible that the DAT file exists and it just doesn't contain the needed resource.
			snprintf_check(error_message, sizeof(error_message), "Can't load sprites from resource %d.\nThe last opened data file is: %s\nPress any key to quit.", resource, dat_chain_ptr->filename);
			showmessage(error_message, 1, &key_test_quit);
			quit(1);
		}
		return NULL;
	}

	dat_pal_type* pal_ptr = &shpl->palette;
	if (graphics_mode == gmMcgaVga) {
		if (palette_bits == 0) {
			/*
			palette_bits = add_palette_bits(pal_ptr->n_colors);
			if (palette_bits == 0) {
				quit(1);
			}
			*/
		} else {
			chtab_palette_bits |= palette_bits;
			//has_palette_bits = 0;
		}
		pal_ptr->row_bits = palette_bits;
	}

	int n_images = shpl->n_images;
	int image_offset = 0;
	// The Mac princess room keeps its props at 962..975 instead of DOS 952..963.
	bool mac_princess_room = resource == 950 && mac_has_image("PV", 975);
	if (mac_princess_room) {
		n_images = 15;
		image_offset = 10;
	}
	// The Mac potion table has ten more images (the green and blue bubbles).
	if (resource == 150 && mac_has_image("PRINCE", 183)) {
		n_images = MAX(n_images, 33);
	}
	size_t alloc_size = sizeof(chtab_type) + sizeof(void*) * n_images;
	chtab_type* chtab = (chtab_type*) malloc(alloc_size);
	memset(chtab, 0, alloc_size);
	chtab->n_images = n_images;
	for (int i = 1; i <= n_images; i++) {
		chtab->images[i - 1] = load_image(resource + i + (i > 1 ? image_offset : 0), pal_ptr);
	}
	set_loaded_palette(pal_ptr);
	return chtab;
}

// seg009:11A8
void free_chtab(chtab_type* chtab_ptr) {
	image_type* curr_image;
	if (graphics_mode == gmMcgaVga && chtab_ptr->has_palette_bits) {
		chtab_palette_bits &= ~ chtab_ptr->chtab_palette_bits;
	}
	word n_images = chtab_ptr->n_images;
	for (word id = 0; id < n_images; ++id) {
		curr_image = chtab_ptr->images[id];
		if (curr_image) {
			SDL_DestroySurface(curr_image);
		}
	}
	free(chtab_ptr);
}

// seg009:8CE6
void decompress_rle_lr(byte* destination, const byte* source, int dest_length) {
	const byte* src_pos = source;
	byte* dest_pos = destination;
	short rem_length = dest_length;
	while (rem_length) {
		sbyte count = *src_pos;
		src_pos++;
		if (count >= 0) { // copy
			++count;
			do {
				*dest_pos = *src_pos;
				dest_pos++;
				src_pos++;
				--rem_length;
				--count;
			} while (count && rem_length);
		} else { // repeat
			byte al = *src_pos;
			src_pos++;
			count = -count;
			do {
				*dest_pos = al;
				dest_pos++;
				--rem_length;
				--count;
			} while (count && rem_length);
		}
	}
}

// seg009:8D1C
void decompress_rle_ud(byte* destination, const byte* source, int dest_length, int width, int height) {
	short rem_height = height;
	const byte* src_pos = source;
	byte* dest_pos = destination;
	short rem_length = dest_length;
	--dest_length;
	--width;
	while (rem_length) {
		sbyte count = *src_pos;
		src_pos++;
		if (count >= 0) { // copy
			++count;
			do {
				*dest_pos = *src_pos;
				dest_pos++;
				src_pos++;
				dest_pos += width;
				--rem_height;
				if (rem_height == 0) {
					dest_pos -= dest_length;
					rem_height = height;
				}
				--rem_length;
				--count;
			} while (count && rem_length);
		} else { // repeat
			byte al = *src_pos;
			src_pos++;
			count = -count;
			do {
				*dest_pos = al;
				dest_pos++;
				dest_pos += width;
				--rem_height;
				if (rem_height == 0) {
					dest_pos -= dest_length;
					rem_height = height;
				}
				--rem_length;
				--count;
			} while (count && rem_length);
		}
	}
}

// seg009:90FA
byte* decompress_lzg_lr(byte* dest, const byte* source, int dest_length) {
	byte* window = (byte*) malloc(0x400);
	if (window == NULL) return NULL;
	memset(window, 0, 0x400);
	byte* window_pos = window + 0x400 - 0x42; // bx
	short remaining = dest_length; // cx
	byte* window_end = window + 0x400; // dx
	const byte* source_pos = source;
	byte* dest_pos = dest;
	word mask = 0;
	do {
		mask >>= 1;
		if ((mask & 0xFF00) == 0) {
			mask = *source_pos | 0xFF00;
			source_pos++;
		}
		if (mask & 1) {
			*window_pos = *dest_pos = *source_pos;
			window_pos++;
			dest_pos++;
			source_pos++;
			if (window_pos >= window_end) window_pos = window;
			--remaining;
		} else {
			word copy_info = *source_pos;
			source_pos++;
			copy_info = (copy_info << 8) | *source_pos;
			source_pos++;
			byte* copy_source = window + (copy_info & 0x3FF);
			byte copy_length = (copy_info >> 10) + 3;
			do {
				*window_pos = *dest_pos = *copy_source;
				window_pos++;
				dest_pos++;
				copy_source++;
				if (copy_source >= window_end) copy_source = window;
				if (window_pos >= window_end) window_pos = window;
				--remaining;
				--copy_length;
			} while (remaining && copy_length);
		}
	} while (remaining);
//	end:
	free(window);
	return dest;
}

// seg009:91AD
byte* decompress_lzg_ud(byte* dest, const byte* source, int dest_length, int stride, int height) {
	byte* window = (byte*) malloc(0x400);
	if (window == NULL) return NULL;
	memset(window, 0, 0x400);
	byte* window_pos = window + 0x400 - 0x42; // bx
	short remaining = height; // cx
	byte* window_end = window + 0x400; // dx
	const byte* source_pos = source;
	byte* dest_pos = dest;
	word mask = 0;
	short dest_end = dest_length - 1;
	do {
		mask >>= 1;
		if ((mask & 0xFF00) == 0) {
			mask = *source_pos | 0xFF00;
			source_pos++;
		}
		if (mask & 1) {
			*window_pos = *dest_pos = *source_pos;
			window_pos++;
			source_pos++;
			dest_pos += stride;
			--remaining;
			if (remaining == 0) {
				dest_pos -= dest_end;
				remaining = height;
			}
			if (window_pos >= window_end) window_pos = window;
			--dest_length;
		} else {
			word copy_info = *source_pos;
			source_pos++;
			copy_info = (copy_info << 8) | *source_pos;
			source_pos++;
			byte* copy_source = window + (copy_info & 0x3FF);
			byte copy_length = (copy_info >> 10) + 3;
			do {
				*window_pos = *dest_pos = *copy_source;
				window_pos++;
				copy_source++;
				dest_pos += stride;
				--remaining;
				if (remaining == 0) {
					dest_pos -= dest_end;
					remaining = height;
				}
				if (copy_source >= window_end) copy_source = window;
				if (window_pos >= window_end) window_pos = window;
				--dest_length;
				--copy_length;
			} while (dest_length && copy_length);
		}
	} while (dest_length);
//	end:
	free(window);
	return dest;
}

// seg009:938E
void decompr_img(byte* dest, const image_data_type* source, int decomp_size, int cmeth, int stride) {
	switch (cmeth) {
		case 0: // RAW left-to-right
			memcpy(dest, &source->data, decomp_size);
			break;
		case 1: // RLE left-to-right
			decompress_rle_lr(dest, source->data, decomp_size);
			break;
		case 2: // RLE up-to-down
			decompress_rle_ud(dest, source->data, decomp_size, stride, SDL_Swap16LE(source->height));
			break;
		case 3: // LZG left-to-right
			decompress_lzg_lr(dest, source->data, decomp_size);
			break;
		case 4: // LZG up-to-down
			decompress_lzg_ud(dest, source->data, decomp_size, stride, SDL_Swap16LE(source->height));
			break;
	}
}

int calc_stride(image_data_type* image_data) {
	int width = SDL_Swap16LE(image_data->width);
	int flags = SDL_Swap16LE(image_data->flags);
	int depth = ((flags >> 12) & 7) + 1;
	return (depth * width + 7) / 8;
}

byte* conv_to_8bpp(byte* in_data, int width, int height, int stride, int depth) {
	byte* out_data = (byte*) malloc(width * height);
	int pixels_per_byte = 8 / depth;
	int mask = (1 << depth) - 1;
	for (int y = 0; y < height; ++y) {
		byte* in_pos = in_data + y * stride;
		byte* out_pos = out_data + y * width;
		for (int x_pixel = 0, x_byte = 0; x_byte < stride; ++x_byte) {
			byte v = *in_pos;
			int shift = 8;
			for (int pixel_in_byte = 0; pixel_in_byte < pixels_per_byte && x_pixel < width; ++pixel_in_byte, ++x_pixel) {
				shift -= depth;
				*out_pos = (v >> shift) & mask;
				++out_pos;
			}
			++in_pos;
		}
	}
	return out_data;
}

image_type* decode_image(image_data_type* image_data, dat_pal_type* palette) {
	int height = SDL_Swap16LE(image_data->height);
	if (height == 0) return NULL;
	int width = SDL_Swap16LE(image_data->width);
	int flags = SDL_Swap16LE(image_data->flags);
	int depth = ((flags >> 12) & 7) + 1;
	int cmeth = (flags >> 8) & 0x0F;
	int stride = calc_stride(image_data);
	int dest_size = stride * height;
	byte* dest = (byte*) malloc(dest_size);
	memset(dest, 0, dest_size);
	decompr_img(dest, image_data, dest_size, cmeth, stride);
	byte* image_8bpp = conv_to_8bpp(dest, width, height, stride, depth);
	free(dest);
	dest = NULL;
	image_type* image = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_INDEX8);
	if (image == NULL) {
		sdlperror("decode_image: SDL_CreateRGBSurface");
		quit(1);
	}
	if (!SDL_LockSurface(image)) {
		sdlperror("decode_image: SDL_LockSurface");
	}
	for (int y = 0; y < height; ++y) {
		// fill image with data
		memcpy((byte*)image->pixels + y * image->pitch, image_8bpp + y * width, width);
	}
	SDL_UnlockSurface(image);
	free(image_8bpp);
	image_8bpp = NULL;
	SDL_Color colors[16];
	for (int i = 0; i < 16; ++i) {
		colors[i].r = palette->vga[i].r << 2;
		colors[i].g = palette->vga[i].g << 2;
		colors[i].b = palette->vga[i].b << 2;
		colors[i].a = SDL_ALPHA_OPAQUE;
	}
	// Force 0th color to be black for non-transparent blitters. (hitpoints, shadow)
	// This is needed to remove the colored rectangles around hitpoints and the shadow, when using Brain's SNES graphics for example.
	colors[0].r = 0;
	colors[0].g = 0;
	colors[0].b = 0;
	colors[0].a = SDL_ALPHA_TRANSPARENT;
	SDL_Palette* img_pal = SDL_CreatePalette(16);
	if (img_pal) {
		SDL_SetPaletteColors(img_pal, colors, 0, 16);
		SDL_SetSurfacePalette(image, img_pal);
		SDL_DestroyPalette(img_pal);
	}
	return image;
}

// Load a PNG from memory into a 32-bit RGBA surface.
static SDL_Surface* load_png_memory_as_rgba(const void* png_data, int png_size) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
	SDL_IOStream* png_io = SDL_IOFromConstMem(png_data, png_size);
	SDL_Surface* loaded = png_io ? SDL_LoadPNG_IO(png_io, true) : NULL;
	if (loaded == NULL || loaded->format == SDL_PIXELFORMAT_RGBA32) {
		return loaded;
	}
	SDL_Surface* surface = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
	SDL_DestroySurface(loaded);
	return surface;
#else
	int w, h;
	stbi_uc* pixels = stbi_load_from_memory((const stbi_uc*)png_data, png_size, &w, &h, NULL, STBI_rgb_alpha);
	if (pixels == NULL) {
		return NULL;
	}
	SDL_Surface* surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
	if (surface == NULL || !SDL_LockSurface(surface)) {
		SDL_DestroySurface(surface);
		stbi_image_free(pixels);
		return NULL;
	}
	for (int y = 0; y < h; ++y) {
		memcpy((Uint8*)surface->pixels + y * surface->pitch,
		       pixels + y * w * 4, (size_t)w * 4);
	}
	SDL_UnlockSurface(surface);
	stbi_image_free(pixels);
	return surface;
#endif
}

// Load a PNG file from disk into a 32-bit RGBA surface.
SDL_Surface* load_png_file_as_surface(const char* path) {
	size_t size = 0;
	void* data = SDL_LoadFile(path, &size);
	if (data == NULL) {
		return NULL;
	}
	SDL_Surface* surface = load_png_memory_as_rgba(data, (int)size);
	SDL_free(data);
	return surface;
}

#define ONE_BIT_PROPERTY "sdlpop.one_bit" // a 1-bit image in the DOS files: only a mask

// Load a PNG from memory. SDL3 Image was very slow at loading PNGs in batches
// so we switched to stb_image (and stb_image_write for screenshot.c).
//
// Uses the PNG's embedded PLTE for exact palette-index recovery (stb_image expands
// pixels via PLTE, so matching against PLTE always gives the original indices).
//
// Index 0 is forced transparent, matching decode_image() behaviour.
// PNGs without a PLTE are loaded as RGBA instead.
static image_type* load_png_image(const void* png_data, int png_size) {
	static const Uint8 png_sig[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
	SDL_Color plte[256];      // original PLTE colours — used for surface palette
	SDL_Color lut[256];       // lookup colours — patched to be unique for reverse mapping
	int plte_count = 0;
	int plte_data_offset = 0; // byte offset of PLTE RGB data within png_data

	if (png_size > 8 && memcmp(png_data, png_sig, 8) == 0) {
		const Uint8* chunk = (const Uint8*)png_data + 8;
		const Uint8* stream_end = (const Uint8*)png_data + png_size;
		while (chunk + 12 <= stream_end) {
			Uint32 chunk_len = ((Uint32)chunk[0] << 24) | ((Uint32)chunk[1] << 16) | ((Uint32)chunk[2] << 8) | chunk[3];
			if (chunk + 12 + chunk_len > stream_end) {
				break;
			}
			if (memcmp(chunk + 4, "PLTE", 4) == 0 && chunk_len <= 768) {
				plte_count = (int)(chunk_len / 3);
				plte_data_offset = (int)((chunk + 8) - (const Uint8*)png_data);
				for (int i = 0; i < plte_count; ++i) {
					plte[i].r = lut[i].r = chunk[8 + i * 3];
					plte[i].g = lut[i].g = chunk[8 + i * 3 + 1];
					plte[i].b = lut[i].b = chunk[8 + i * 3 + 2];
					plte[i].a = lut[i].a = SDL_ALPHA_OPAQUE;
				}
				break;
			} else if (memcmp(chunk + 4, "IDAT", 4) == 0) {
				break;
			}
			chunk += 12 + chunk_len;
		}
	}
	if (plte_count == 0) {
		return load_png_memory_as_rgba(png_data, png_size);
	}

	// For each PLTE entry that duplicates an earlier entry's colour, assign a unique
	// placeholder so the RGB round-trip is predictable. The title text background
	// changes one of the indexed colors at runtime which matches other colors in the
	// palette.
	void* png_copy = NULL;
	if (plte_count > 0) {
		bool changed = false;
		for (int i = 1; i < plte_count; ++i) {
			for (int j = 0; j < i; ++j) {
				if (lut[i].r == lut[j].r && lut[i].g == lut[j].g && lut[i].b == lut[j].b) {
					lut[i].r = 1;
					lut[i].g = 0;
					lut[i].b = (Uint8)i;
					changed = true;
					break;
				}
			}
		}
		if (changed) {
			png_copy = malloc(png_size);
			if (png_copy) {
				memcpy(png_copy, png_data, png_size);
				Uint8* p = (Uint8*)png_copy + plte_data_offset;
				for (int i = 0; i < plte_count; ++i) {
					p[i * 3 + 0] = lut[i].r;
					p[i * 3 + 1] = lut[i].g;
					p[i * 3 + 2] = lut[i].b;
				}
			}
		}
	}

	int img_w, img_h;

#if SDL_VERSION_ATLEAST(3, 4, 0)
	SDL_IOStream* png_io = SDL_IOFromConstMem(png_copy ? png_copy : png_data, png_size);
	SDL_Surface* decoded = png_io ? SDL_LoadPNG_IO(png_io, true) : NULL;
	free(png_copy);
	if (decoded == NULL) return NULL;
	SDL_Surface* rgb_surface = (decoded->format == SDL_PIXELFORMAT_RGB24)
	                           ? decoded
	                           : SDL_ConvertSurface(decoded, SDL_PIXELFORMAT_RGB24);
	if (rgb_surface != decoded) SDL_DestroySurface(decoded);
	if (rgb_surface == NULL || !SDL_LockSurface(rgb_surface)) {
		SDL_DestroySurface(rgb_surface);
		return NULL;
	}
	img_w = rgb_surface->w;
	img_h = rgb_surface->h;
	const Uint8* pixels = (const Uint8*)rgb_surface->pixels;
	int pixels_pitch = rgb_surface->pitch;
#else
	stbi_uc* pixels = stbi_load_from_memory(
	                      (const stbi_uc*)(png_copy ? png_copy : png_data),
	                      png_size, &img_w, &img_h, NULL, STBI_rgb);
	free(png_copy);
	if (pixels == NULL) return NULL;
	int pixels_pitch = img_w * 3;
#endif

	image_type* result = NULL;
	image_type* surface = SDL_CreateSurface(img_w, img_h, SDL_PIXELFORMAT_INDEX8);
	if (surface == NULL) {
		goto cleanup;
	}

	SDL_Color surface_palette[256] = {0};
	memcpy(surface_palette, plte, plte_count * sizeof(SDL_Color));
	surface_palette[0].a = SDL_ALPHA_TRANSPARENT;
	int pal_size = SDL_max(plte_count, 16);
	SDL_SetBooleanProperty(SDL_GetSurfaceProperties(surface), ONE_BIT_PROPERTY, plte_count <= 2);
	SDL_Palette* sdl_palette = SDL_CreatePalette(pal_size);

	if (sdl_palette) {
		SDL_SetPaletteColors(sdl_palette, surface_palette, 0, pal_size);
		SDL_SetSurfacePalette(surface, sdl_palette);
		SDL_DestroyPalette(sdl_palette);
	}

	if (!SDL_LockSurface(surface)) {
		SDL_DestroySurface(surface);
		goto cleanup;
	}

	// Map each RGB pixel back to its palette index.
	Uint32 lut_keys[256];
	for (int ci = 0; ci < plte_count; ++ci)
		lut_keys[ci] = ((Uint32)lut[ci].r << 16) | ((Uint32)lut[ci].g << 8) | lut[ci].b;

	for (int y = 0; y < img_h; ++y) {
		const Uint8* src_row = pixels + y * pixels_pitch;
		Uint8* dst_row = (Uint8*)surface->pixels + y * surface->pitch;
		for (int x = 0; x < img_w; ++x) {
			Uint32 pix = ((Uint32)src_row[x * 3] << 16) | ((Uint32)src_row[x * 3 + 1] << 8) | src_row[x * 3 + 2];
			Uint8 index = 0;
			for (int ci = 0; ci < plte_count; ++ci) {
				if (lut_keys[ci] == pix) {
					index = (Uint8)ci;
					break;
				}
			}
			dst_row[x] = index;
		}
	}

	SDL_UnlockSurface(surface);
	result = surface;

cleanup:
#if SDL_VERSION_ATLEAST(3, 4, 0)
	SDL_UnlockSurface(rgb_surface);
	SDL_DestroySurface(rgb_surface);
#else
	stbi_image_free(pixels);
#endif
	return result;
}

static image_type* load_dos_image(int resource_id, dat_pal_type* palette);
void load_from_opendats_metadata(int resource_id, const char* extension, FILE** out_fp, data_location* result, byte* checksum, int* size, dat_type** out_pointer);

// The DAT (or folder) a DOS image would load from.
static dat_type* find_image_dat(int resource_id) {
	dat_type* pointer = NULL;
	data_location result;
	byte checksum;
	int size;
	FILE* fp = NULL;
	load_from_opendats_metadata(resource_id, "png", &fp, &result, &checksum, &size, &pointer);
	if (result == data_none) return NULL;
	if (result == data_directory) fclose(fp);
	return pointer;
}

// The size of a DOS image, read from its header without decoding the image: collisions use it.
static void get_dos_image_size(int resource_id, int* width, int* height) {
	data_location result;
	int size;
	byte* data = load_from_opendats_alloc(resource_id, "png", &result, &size);
	*width = *height = 0;
	if (result == data_DAT && size >= (int)sizeof(image_data_type)) {
		const image_data_type* header = (const image_data_type*)data;
		if (SDL_Swap16LE(header->height) != 0) { // decode_image() returns no image then
			*width = SDL_Swap16LE(header->width);
			*height = SDL_Swap16LE(header->height);
		}
	} else if (result == data_directory && size >= 24 && memcmp(data + 12, "IHDR", 4) == 0) {
		*width = (data[16] << 24) | (data[17] << 16) | (data[18] << 8) | data[19];
		*height = (data[20] << 24) | (data[21] << 16) | (data[22] << 8) | data[23];
	}
	free(data);
}

// seg009:121A
image_type* load_image(int resource_id, dat_pal_type* palette) {
	image_type* image = load_mac_image(resource_id, load_png_image);
	if (image == NULL) {
		image = load_dos_image(resource_id, palette);
		if (image != NULL && uses_mac_graphics() && mac_blanks_missing_image(find_image_dat(resource_id), resource_id)) {
			// No Mac art: draw nothing, so the gap shows, but keep the DOS size for collisions.
			image_type* blank = SDL_DuplicateSurface(image);
			if (blank != NULL && SDL_FillSurfaceRect(blank, NULL, 0)) {
				SDL_SetSurfaceColorKey(blank, true, 0);
				set_mac_image_dos_size(blank, image->w, image->h);
				SDL_DestroySurface(image);
				image = blank;
			} else {
				SDL_DestroySurface(blank);
			}
		}
		if (image != NULL && uses_snes_graphics()) {
			// SNES sprites have other sizes; collisions use the DOS size.
			pause_snes_resources(true);
			int dos_width, dos_height;
			get_dos_image_size(resource_id, &dos_width, &dos_height);
			pause_snes_resources(false);
			set_mac_image_dos_size(image, dos_width, dos_height);
		}
		return image;
	}
	// Remember the DOS size: collisions are computed from it.
	int dos_width, dos_height;
	get_dos_image_size(resource_id, &dos_width, &dos_height);
	set_mac_image_dos_size(image, dos_width, dos_height);
	if (!SDL_SetSurfaceColorKey(image, true, 0)) {
		sdlperror("load_image: SDL_SetSurfaceColorKey");
		quit(1);
	}
	return image;
}

// The colour each EGA palette register shows: PRINCE.EXE sets register 13 to black.
static const byte ega_register_colors[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0, 14, 15};

static SDL_Color ega_register_rgb(int ega_register) {
	const rgb_type* color = &custom->vga_palette[ega_register_colors[ega_register]];
	SDL_Color result = {color->r << 2, color->g << 2, color->b << 2, SDL_ALPHA_OPAQUE};
	if (ega_register == 13) {
		// Not pure black: a flash recolours only register 0, and set_bg_attr() finds it by pure black.
		result.b = 1;
	}
	return result;
}

// The CGA colours: the original's (BIOS palette 1, bright), then the cga2 option's.
static const SDL_Color cga_palettes[][4] = {
	{{0x00, 0x00, 0x00, 0xFF}, {0x55, 0xFF, 0xFF, 0xFF}, {0xFF, 0x55, 0xFF, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}},
	{{0x00, 0x00, 0x00, 0xFF}, {0x8C, 0x8C, 0x9C, 0xFF}, {0xFF, 0x55, 0x55, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}},
};

int cga_palette_count(void) {
	return COUNT(cga_palettes);
}

// The 4-bit images of the EGA and CGA games: pixel p at (x, y) shows entry 16 * (2 * (y & 1) + (x & 1)) + p of
// ega[] (nibbles) or cga[] (2-bit values), a 2x2 dither. Image pixel 16 + c is colour c; 0 stays transparent.
static void convert_image_to_ega(image_type* image, const dat_pal_type* palette) {
	if (image->format != SDL_PIXELFORMAT_INDEX8 || !SDL_LockSurface(image)) {
		return;
	}
	bool all_4_bit = true;
	for (int y = 0; y < image->h && all_4_bit; ++y) {
		const byte* row = (const byte*)image->pixels + y * image->pitch;
		for (int x = 0; x < image->w; ++x) {
			if (row[x] > 15) {
				all_4_bit = false;
				break;
			}
		}
	}
	if (all_4_bit) {
		for (int y = 0; y < image->h; ++y) {
			byte* row = (byte*)image->pixels + y * image->pitch;
			for (int x = 0; x < image->w; ++x) {
				int pixel = row[x];
				if (pixel == 0) {
					continue;
				}
				int entry = 16 * (2 * (y & 1) + (x & 1)) + pixel;
				int color;
				if (graphics_mode == gmCga || graphics_mode == gmHgaHerc) {
					color = (palette->cga[entry >> 2] >> (6 - 2 * (entry & 3))) & 3;
				} else {
					color = (entry & 1) ? (palette->ega[entry >> 1] & 0x0F) : (palette->ega[entry >> 1] >> 4);
					if (pixel == 14 && ega_title_frame_register >= 0) {
						color = ega_title_frame_register;
					}
				}
				row[x] = 16 + color;
			}
		}
	}
	SDL_UnlockSurface(image);
	if (!all_4_bit) {
		return;
	}
	SDL_Color colors[32] = {{0}};
	colors[0].a = SDL_ALPHA_TRANSPARENT;
	for (int i = 1; i < 16; ++i) {
		colors[i].a = SDL_ALPHA_OPAQUE;
	}
	for (int color = 0; color < 16; ++color) {
		if (graphics_mode == gmHgaHerc) {
			// Markers that make_herc_screen() turns into the colour's two bits.
			colors[16 + color].r = colors[16 + color].g = colors[16 + color].b = color & 3;
			colors[16 + color].a = SDL_ALPHA_OPAQUE;
		} else if (graphics_mode == gmCga) {
			colors[16 + color] = cga_palettes[cga_palette][color & 3];
		} else {
			colors[16 + color] = ega_register_rgb(color);
		}
	}
	SDL_Palette* ega_palette = SDL_CreatePalette(32);
	if (ega_palette != NULL) {
		SDL_SetPaletteColors(ega_palette, colors, 0, 32);
		SDL_SetSurfacePalette(image, ega_palette);
		SDL_DestroyPalette(ega_palette);
	}
}

static image_type* load_dos_image(int resource_id, dat_pal_type* palette) {
	data_location result;
	int size;
	void* image_data = load_from_opendats_alloc(resource_id, "png", &result, &size);
	image_type* image = NULL;
	bool four_bit = false;
	switch (result) {
		case data_none:
			return NULL;
		case data_DAT:
			image = decode_image((image_data_type*) image_data, palette);
			four_bit = ((SDL_Swap16LE(((image_data_type*) image_data)->flags) >> 12) & 7) == 3;
			break;
		case data_directory:
			image = load_png_image(image_data, size);
			if (image != NULL) {
				SDL_Palette* png_palette = SDL_GetSurfacePalette(image);
				four_bit = png_palette != NULL;
			}
			break;
	}
	if (image_data != NULL) free(image_data);
	if (image != NULL && four_bit && (graphics_mode == gmEga || graphics_mode == gmTga || graphics_mode == gmCga || graphics_mode == gmHgaHerc) && palette != NULL) {
		convert_image_to_ega(image, palette);
	}
	if (image != NULL) {
		if (!SDL_SetSurfaceColorKey(image, true, 0)) {
			sdlperror("load_image: SDL_SetSurfaceColorKey");
			quit(1);
		}
		if (graphics_mode == gmMcgaVga && palette != NULL && palette->row_bits != 0) {
			set_image_palette_row(image, find_first_pal_row(palette->row_bits));
		}
	}
	return image;
}

// seg009:13C4
void draw_image_transp(image_type* image, image_type* mask, int xpos, int ypos) {
	if (graphics_mode == gmMcgaVga || graphics_mode == gmEga || graphics_mode == gmTga || graphics_mode == gmCga || graphics_mode == gmHgaHerc) {
		draw_image_transp_vga(image, xpos, ypos);
	} else {
		// ...
	}
}

// seg009:157E
int set_joy_mode() {
	// stub
	int num_joysticks = 0;
	SDL_JoystickID* joystick_ids = SDL_GetJoysticks(&num_joysticks);
	if (num_joysticks < 1) {
		is_joyst_mode = 0;
	} else {
		if (gamecontrollerdb_file[0] != '\0') {
			SDL_AddGamepadMappingsFromFile(gamecontrollerdb_file);
		}

		if (SDL_IsGamepad(joystick_ids[0])) {
			sdl_controller_ = SDL_OpenGamepad(joystick_ids[0]);
			if (sdl_controller_ == NULL) {
				is_joyst_mode = 0;
			} else {
				is_joyst_mode = 1;
			}
		}
		// We have a joystick connected, but it's NOT compatible with the SDL_Gamepad
		// interface, so we resort to the classic SDL_Joystick interface instead
		else {
			sdl_joystick_ = SDL_OpenJoystick(joystick_ids[0]);
			is_joyst_mode = 1;
			using_sdl_joystick_interface = 1;
		}
	}
	SDL_free(joystick_ids);
	if (enable_controller_rumble && is_joyst_mode) {
		int haptic_count = 0;
		SDL_HapticID* haptic_ids = SDL_GetHaptics(&haptic_count);
		if (haptic_ids && haptic_count > 0) {
			sdl_haptic = SDL_OpenHaptic(haptic_ids[0]);
			SDL_InitHapticRumble(sdl_haptic);
		}
		SDL_free(haptic_ids);
	} else {
		sdl_haptic = NULL;
	}

	is_keyboard_mode = !is_joyst_mode;
	return is_joyst_mode;
}

static void add_color_numbers(SDL_Surface* surface);
static byte* get_color_numbers(SDL_Surface* surface);

// seg009:178B
surface_type* make_offscreen_buffer(const rect_type* rect) {
	// stub
	int scale = get_render_scale();
#ifndef USE_ALPHA
	// Bit order matches onscreen buffer, good for fading.
	surface_type* surface = SDL_CreateSurface(rect->right * scale, rect->bottom * scale, SURFACE_FORMAT_24BPP);
#else
	surface_type* surface = SDL_CreateSurface(rect->right * scale, rect->bottom * scale, SURFACE_FORMAT_32BPP);
#endif
	add_color_numbers(surface);
	return surface;
}

// seg009:17BD
void free_surface(surface_type* surface) {
	SDL_DestroySurface(surface);
}

// seg009:17EA
void free_peel(peel_type* peel_ptr) {
	SDL_DestroySurface(peel_ptr->peel);
	free(peel_ptr);
}

// seg009:182F
void set_hc_pal() {
	// stub
	if (graphics_mode == gmMcgaVga || graphics_mode == gmCga || graphics_mode == gmHgaHerc) {
		// CGA text and the flash's background use the 16 CGA colours; images have their own 4.
		// Hercules turns those 16 into dot patterns (make_herc_screen()).
		set_pal_arr(0, 16, custom->vga_palette);
	} else if (graphics_mode == gmEga || graphics_mode == gmTga) {
		for (int i = 0; i < 16; ++i) {
			const rgb_type* color = &custom->vga_palette[ega_register_colors[i]];
			set_pal(i, color->r, color->g, color->b);
		}
	} else {
		// ...
	}
}

// seg009:2446
void flip_not_ega(byte* memory, int height, int stride) {
	byte* row_buffer = (byte*) malloc(stride);
	byte* top_ptr;
	byte* bottom_ptr;
	bottom_ptr = top_ptr = memory;
	bottom_ptr += (height - 1) * stride;
	short rem_rows = height >> 1;
	do {
		memcpy(row_buffer, top_ptr, stride);
		memcpy(top_ptr, bottom_ptr, stride);
		memcpy(bottom_ptr, row_buffer, stride);
		top_ptr += stride;
		bottom_ptr -= stride;
		--rem_rows;
	} while (rem_rows);
	free(row_buffer);
}

// seg009:19B1
void flip_screen(surface_type* surface) {
	// The screen is not planar in any mode here.
	if (!SDL_LockSurface(surface)) {
		sdlperror("flip_screen: SDL_LockSurface");
		quit(1);
	}
	flip_not_ega((byte*) surface->pixels, surface->h, surface->pitch);
	SDL_UnlockSurface(surface);
}

#ifndef USE_FADE
// seg009:19EF
void fade_in_2(surface_type* source_surface, int which_rows) {
	// stub
	method_1_blit_rect(onscreen_surface_, source_surface, &screen_rect, &screen_rect, 0);
}

// seg009:1CC9
void fade_out_2(int rows) {
	// stub
}
#endif // USE_FADE

// seg009:2288
void draw_image_transp_vga(image_type* image, int xpos, int ypos) {
	// stub
	method_6_blit_img_to_scr(image, xpos, ypos, blitters_10h_transp);
}

#ifdef USE_TEXT


/*const*/ byte hc_font_data[] = {
	0x20, 0x83, 0x07, 0x00, 0x02, 0x00, 0x01, 0x00, 0x01, 0x00, 0xD2, 0x00, 0xD8, 0x00, 0xE5, 0x00,
	0xEE, 0x00, 0xFA, 0x00, 0x07, 0x01, 0x14, 0x01, 0x21, 0x01, 0x2A, 0x01, 0x37, 0x01, 0x44, 0x01,
	0x50, 0x01, 0x5C, 0x01, 0x6A, 0x01, 0x74, 0x01, 0x81, 0x01, 0x8E, 0x01, 0x9B, 0x01, 0xA8, 0x01,
	0xB5, 0x01, 0xC2, 0x01, 0xCF, 0x01, 0xDC, 0x01, 0xE9, 0x01, 0xF6, 0x01, 0x03, 0x02, 0x10, 0x02,
	0x1C, 0x02, 0x2A, 0x02, 0x37, 0x02, 0x42, 0x02, 0x4F, 0x02, 0x5C, 0x02, 0x69, 0x02, 0x76, 0x02,
	0x83, 0x02, 0x90, 0x02, 0x9D, 0x02, 0xAA, 0x02, 0xB7, 0x02, 0xC4, 0x02, 0xD1, 0x02, 0xDE, 0x02,
	0xEB, 0x02, 0xF8, 0x02, 0x05, 0x03, 0x12, 0x03, 0x1F, 0x03, 0x2C, 0x03, 0x39, 0x03, 0x46, 0x03,
	0x53, 0x03, 0x60, 0x03, 0x6D, 0x03, 0x7A, 0x03, 0x87, 0x03, 0x94, 0x03, 0xA1, 0x03, 0xAE, 0x03,
	0xBB, 0x03, 0xC8, 0x03, 0xD5, 0x03, 0xE2, 0x03, 0xEB, 0x03, 0xF9, 0x03, 0x02, 0x04, 0x0F, 0x04,
	0x1C, 0x04, 0x29, 0x04, 0x36, 0x04, 0x43, 0x04, 0x50, 0x04, 0x5F, 0x04, 0x6C, 0x04, 0x79, 0x04,
	0x88, 0x04, 0x95, 0x04, 0xA2, 0x04, 0xAF, 0x04, 0xBC, 0x04, 0xC9, 0x04, 0xD8, 0x04, 0xE7, 0x04,
	0xF4, 0x04, 0x01, 0x05, 0x0E, 0x05, 0x1B, 0x05, 0x28, 0x05, 0x35, 0x05, 0x42, 0x05, 0x51, 0x05,
	0x5E, 0x05, 0x6B, 0x05, 0x78, 0x05, 0x85, 0x05, 0x8D, 0x05, 0x9A, 0x05, 0xA7, 0x05, 0xBB, 0x05,
	0xD9, 0x05, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x07, 0x00, 0x02, 0x00, 0x01, 0x00, 0xC0, 0xC0,
	0xC0, 0xC0, 0xC0, 0x00, 0xC0, 0x03, 0x00, 0x05, 0x00, 0x01, 0x00, 0xD8, 0xD8, 0xD8, 0x06, 0x00,
	0x07, 0x00, 0x01, 0x00, 0x00, 0x6C, 0xFE, 0x6C, 0xFE, 0x6C, 0x07, 0x00, 0x07, 0x00, 0x01, 0x00,
	0x10, 0x7C, 0xD0, 0x7C, 0x16, 0x7C, 0x10, 0x07, 0x00, 0x08, 0x00, 0x01, 0x00, 0xC3, 0xC6, 0x0C,
	0x18, 0x30, 0x63, 0xC3, 0x07, 0x00, 0x08, 0x00, 0x01, 0x00, 0x38, 0x6C, 0x38, 0x7A, 0xCC, 0xCE,
	0x7B, 0x03, 0x00, 0x03, 0x00, 0x01, 0x00, 0x60, 0x60, 0xC0, 0x07, 0x00, 0x04, 0x00, 0x01, 0x00,
	0x30, 0x60, 0xC0, 0xC0, 0xC0, 0x60, 0x30, 0x07, 0x00, 0x04, 0x00, 0x01, 0x00, 0xC0, 0x60, 0x30,
	0x30, 0x30, 0x60, 0xC0, 0x06, 0x00, 0x07, 0x00, 0x01, 0x00, 0x00, 0x6C, 0x38, 0xFE, 0x38, 0x6C,
	0x06, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x30, 0x30, 0xFC, 0x30, 0x30, 0x08, 0x00, 0x03, 0x00,
	0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x60, 0x60, 0xC0, 0x04, 0x00, 0x04, 0x00, 0x01, 0x00,
	0x00, 0x00, 0x00, 0xF0, 0x07, 0x00, 0x02, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0,
	0xC0, 0x07, 0x00, 0x08, 0x00, 0x01, 0x00, 0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0x07, 0x00,
	0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0x78, 0x07, 0x00, 0x06, 0x00, 0x01,
	0x00, 0x30, 0x70, 0xF0, 0x30, 0x30, 0x30, 0xFC, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC,
	0x0C, 0x18, 0x30, 0x60, 0xFC, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0x0C, 0x18, 0x0C,
	0xCC, 0x78, 0x07, 0x00, 0x07, 0x00, 0x01, 0x00, 0x1C, 0x3C, 0x6C, 0xCC, 0xFE, 0x0C, 0x0C, 0x07,
	0x00, 0x06, 0x00, 0x01, 0x00, 0xF8, 0xC0, 0xC0, 0xF8, 0x0C, 0x0C, 0xF8, 0x07, 0x00, 0x06, 0x00,
	0x01, 0x00, 0x78, 0xC0, 0xC0, 0xF8, 0xCC, 0xCC, 0x78, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xFC,
	0x0C, 0x18, 0x30, 0x30, 0x30, 0x30, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0xCC, 0x78,
	0xCC, 0xCC, 0x78, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0xCC, 0x7C, 0x0C, 0xCC, 0x78,
	0x06, 0x00, 0x02, 0x00, 0x01, 0x00, 0x00, 0xC0, 0xC0, 0x00, 0xC0, 0xC0, 0x08, 0x00, 0x03, 0x00,
	0x01, 0x00, 0x00, 0x60, 0x60, 0x00, 0x00, 0x60, 0x60, 0xC0, 0x07, 0x00, 0x05, 0x00, 0x01, 0x00,
	0x18, 0x30, 0x60, 0xC0, 0x60, 0x30, 0x18, 0x05, 0x00, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0xF0,
	0x00, 0xF0, 0x07, 0x00, 0x05, 0x00, 0x01, 0x00, 0xC0, 0x60, 0x30, 0x18, 0x30, 0x60, 0xC0, 0x07,
	0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0x0C, 0x18, 0x30, 0x00, 0x30, 0x07, 0x00, 0x06, 0x00,
	0x01, 0x00, 0x78, 0xCC, 0xDC, 0xDC, 0xD8, 0xC0, 0x78, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78,
	0xCC, 0xCC, 0xFC, 0xCC, 0xCC, 0xCC, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xF8, 0xCC, 0xCC, 0xF8,
	0xCC, 0xCC, 0xF8, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0xC0, 0xC0, 0xC0, 0xCC, 0x78,
	0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xF8, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xF8, 0x07, 0x00, 0x05,
	0x00, 0x01, 0x00, 0xF8, 0xC0, 0xC0, 0xF0, 0xC0, 0xC0, 0xF8, 0x07, 0x00, 0x05, 0x00, 0x01, 0x00,
	0xF8, 0xC0, 0xC0, 0xF0, 0xC0, 0xC0, 0xC0, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0xC0,
	0xDC, 0xCC, 0xCC, 0x78, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xCC, 0xCC, 0xCC, 0xFC, 0xCC, 0xCC,
	0xCC, 0x07, 0x00, 0x04, 0x00, 0x01, 0x00, 0xF0, 0x60, 0x60, 0x60, 0x60, 0x60, 0xF0, 0x07, 0x00,
	0x06, 0x00, 0x01, 0x00, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0xCC, 0x78, 0x07, 0x00, 0x07, 0x00, 0x01,
	0x00, 0xC6, 0xCC, 0xD8, 0xF0, 0xD8, 0xCC, 0xC6, 0x07, 0x00, 0x05, 0x00, 0x01, 0x00, 0xC0, 0xC0,
	0xC0, 0xC0, 0xC0, 0xC0, 0xF8, 0x07, 0x00, 0x08, 0x00, 0x01, 0x00, 0xC3, 0xE7, 0xFF, 0xDB, 0xC3,
	0xC3, 0xC3, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xCC, 0xCC, 0xEC, 0xFC, 0xDC, 0xCC, 0xCC, 0x07,
	0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0x78, 0x07, 0x00, 0x06, 0x00,
	0x01, 0x00, 0xF8, 0xCC, 0xCC, 0xF8, 0xC0, 0xC0, 0xC0, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78,
	0xCC, 0xCC, 0xCC, 0xCC, 0xD8, 0x6C, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xF8, 0xCC, 0xCC, 0xF8,
	0xD8, 0xCC, 0xCC, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x78, 0xCC, 0xC0, 0x78, 0x0C, 0xCC, 0x78,
	0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xFC, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x07, 0x00, 0x06,
	0x00, 0x01, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0x7C, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00,
	0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0x78, 0x30, 0x07, 0x00, 0x08, 0x00, 0x01, 0x00, 0xC3, 0xC3, 0xC3,
	0xDB, 0xFF, 0xE7, 0xC3, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xCC, 0xCC, 0x78, 0x30, 0x78, 0xCC,
	0xCC, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xCC, 0xCC, 0xCC, 0x78, 0x30, 0x30, 0x30, 0x07, 0x00,
	0x08, 0x00, 0x01, 0x00, 0xFF, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xFF, 0x07, 0x00, 0x04, 0x00, 0x01,
	0x00, 0xF0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xF0, 0x07, 0x00, 0x08, 0x00, 0x01, 0x00, 0xC0, 0x60,
	0x30, 0x18, 0x0C, 0x06, 0x03, 0x07, 0x00, 0x04, 0x00, 0x01, 0x00, 0xF0, 0x30, 0x30, 0x30, 0x30,
	0x30, 0xF0, 0x03, 0x00, 0x06, 0x00, 0x01, 0x00, 0x30, 0x78, 0xCC, 0x08, 0x00, 0x06, 0x00, 0x01,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFC, 0x03, 0x00, 0x04, 0x00, 0x01, 0x00, 0xC0,
	0x60, 0x30, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0x78, 0x0C, 0x7C, 0xCC, 0x7C, 0x07,
	0x00, 0x06, 0x00, 0x01, 0x00, 0xC0, 0xC0, 0xF8, 0xCC, 0xCC, 0xCC, 0xF8, 0x07, 0x00, 0x06, 0x00,
	0x01, 0x00, 0x00, 0x00, 0x78, 0xCC, 0xC0, 0xCC, 0x78, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x0C,
	0x0C, 0x7C, 0xCC, 0xCC, 0xCC, 0x7C, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0x78, 0xCC,
	0xFC, 0xC0, 0x7C, 0x07, 0x00, 0x05, 0x00, 0x01, 0x00, 0x38, 0x60, 0xF8, 0x60, 0x60, 0x60, 0x60,
	0x09, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0x78, 0xCC, 0xCC, 0xCC, 0x7C, 0x0C, 0x78, 0x07,
	0x00, 0x06, 0x00, 0x01, 0x00, 0xC0, 0xC0, 0xF8, 0xCC, 0xCC, 0xCC, 0xCC, 0x07, 0x00, 0x02, 0x00,
	0x01, 0x00, 0xC0, 0x00, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0x09, 0x00, 0x04, 0x00, 0x01, 0x00, 0x30,
	0x00, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0xE0, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0xC0, 0xC0,
	0xCC, 0xD8, 0xF0, 0xD8, 0xCC, 0x07, 0x00, 0x02, 0x00, 0x01, 0x00, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0,
	0xC0, 0xC0, 0x07, 0x00, 0x08, 0x00, 0x01, 0x00, 0x00, 0x00, 0xFE, 0xDB, 0xDB, 0xDB, 0xDB, 0x07,
	0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0xF8, 0xCC, 0xCC, 0xCC, 0xCC, 0x07, 0x00, 0x06, 0x00,
	0x01, 0x00, 0x00, 0x00, 0x78, 0xCC, 0xCC, 0xCC, 0x78, 0x09, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00,
	0x00, 0xF8, 0xCC, 0xCC, 0xCC, 0xF8, 0xC0, 0xC0, 0x09, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00,
	0x78, 0xCC, 0xCC, 0xCC, 0x7C, 0x0C, 0x0C, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0x78,
	0xCC, 0xC0, 0xC0, 0xC0, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0x78, 0xC0, 0x78, 0x0C,
	0xF8, 0x07, 0x00, 0x05, 0x00, 0x01, 0x00, 0x60, 0x60, 0xF8, 0x60, 0x60, 0x60, 0x38, 0x07, 0x00,
	0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0x7C, 0x07, 0x00, 0x06, 0x00, 0x01,
	0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0x78, 0x30, 0x07, 0x00, 0x08, 0x00, 0x01, 0x00, 0x00, 0x00,
	0xC3, 0xC3, 0xDB, 0xFF, 0x66, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0xCC, 0x78, 0x30,
	0x78, 0xCC, 0x09, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0x7C, 0x0C,
	0x78, 0x07, 0x00, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00, 0xFC, 0x18, 0x30, 0x60, 0xFC, 0x07, 0x00,
	0x04, 0x00, 0x01, 0x00, 0x30, 0x60, 0x60, 0xC0, 0x60, 0x60, 0x30, 0x07, 0x00, 0x02, 0x00, 0x01,
	0x00, 0xC0, 0xC0, 0xC0, 0x00, 0xC0, 0xC0, 0xC0, 0x07, 0x00, 0x04, 0x00, 0x01, 0x00, 0xC0, 0x60,
	0x60, 0x30, 0x60, 0x60, 0xC0, 0x02, 0x00, 0x07, 0x00, 0x01, 0x00, 0x76, 0xDC, 0x07, 0x00, 0x07,
	0x00, 0x01, 0x00, 0x00, 0x00, 0x70, 0xC4, 0xCC, 0x8C, 0x38, 0x07, 0x00, 0x07, 0x00, 0x01, 0x00,
	0x00, 0x06, 0x0C, 0xD8, 0xF0, 0xE0, 0xC0, 0x08, 0x00, 0x10, 0x00, 0x02, 0x00, 0x7F, 0xFE, 0xCD,
	0xC7, 0xB5, 0xEF, 0xB5, 0xEF, 0x85, 0xEF, 0xB5, 0xEF, 0xB4, 0x6F, 0x08, 0x00, 0x13, 0x00, 0x03,
	0x00, 0x7F, 0xFF, 0xC0, 0xCC, 0x46, 0xE0, 0xB6, 0xDA, 0xE0, 0xBE, 0xDA, 0xE0, 0xBE, 0xC6, 0xE0,
	0xB6, 0xDA, 0xE0, 0xCE, 0xDA, 0x20, 0x7F, 0xFF, 0xC0, 0x08, 0x00, 0x11, 0x00, 0x03, 0x00, 0x7F,
	0xFF, 0x00, 0xC6, 0x73, 0x80, 0xDD, 0xAD, 0x80, 0xCE, 0xEF, 0x80, 0xDF, 0x6F, 0x80, 0xDD, 0xAD,
	0x80, 0xC6, 0x73, 0x80, 0x7F, 0xFF, 0x00
};

static void load_font_character_offsets(rawfont_type* data) {
	int n_chars = data->last_char - data->first_char + 1;
	byte* pos = (byte*) &data->offsets[n_chars];
	for (int index = 0; index < n_chars; ++index) {
		data->offsets[index] = SDL_Swap16LE(pos - (byte*) data);
		image_data_type* image_data = (image_data_type*) pos;
		int image_bytes = SDL_Swap16LE(image_data->height) * calc_stride(image_data);
		pos = (byte*) &image_data->data + image_bytes;
	}
}

font_type load_font_from_data(/*const*/ rawfont_type* data) {
	font_type font;
	font.first_char = data->first_char;
	font.last_char = data->last_char;
	font.height_above_baseline = SDL_Swap16LE(data->height_above_baseline);
	font.height_below_baseline = SDL_Swap16LE(data->height_below_baseline);
	font.space_between_lines = SDL_Swap16LE(data->space_between_lines);
	font.space_between_chars = SDL_Swap16LE(data->space_between_chars);
	int n_chars = font.last_char - font.first_char + 1;
	// Allow loading a font even if the offsets for each character image were not supplied in the raw data.
	if (SDL_Swap16LE(data->offsets[0]) == 0) {
		load_font_character_offsets(data);
	}
	chtab_type* chtab = malloc(sizeof(chtab_type) + sizeof(image_type*) * n_chars);
	// free_chtab() reads these.
	chtab->n_images = n_chars;
	chtab->chtab_palette_bits = 0;
	chtab->has_palette_bits = 0;
	// Make a dummy palette for decode_image().
	dat_pal_type dat_pal;
	memset(&dat_pal, 0, sizeof(dat_pal));
	dat_pal.vga[1].r = dat_pal.vga[1].g = dat_pal.vga[1].b = 0x3F; // white
	for (int index = 0, chr = data->first_char; chr <= data->last_char; ++index, ++chr) {
		/*const*/ image_data_type* image_data = (/*const*/ image_data_type*)((/*const*/ byte*)data + SDL_Swap16LE(data->offsets[index]));
		//image_data->flags=0;
		if (image_data->height == SDL_Swap16LE(0)) image_data->height = SDL_Swap16LE(1); // HACK: decode_image() returns NULL if height==0.
		image_type* image;
		chtab->images[index] = image = decode_image(image_data, &dat_pal);
		if (!SDL_SetSurfaceColorKey(image, true, 0)) {
			sdlperror("load_font_from_data: SDL_SetSurfaceColorKey");
			quit(1);
		}
	}
	font.chtab = chtab;
	return font;
}

// Small font data (hardcoded), defined in menu.c
extern byte hc_small_font_data[];

// A font file has no metrics, so it gets the DOS ones; character N is image 1000+N.
static font_type font_from_sprites(chtab_type* chtab) {
	font_type font = {0x01, 0xFF, 7, 2, 1, 1, chtab};
	if (chtab->n_images < font.last_char) {
		font.last_char = (byte)chtab->n_images;
	}
	return font;
}

static bool hc_font_is_mac(void) {
	if (hc_font.chtab == NULL || 'A' < hc_font.first_char || 'A' > hc_font.last_char) return false;
	image_type* letter = hc_font.chtab->images['A' - hc_font.first_char];
	return letter != NULL && is_native_resolution_image(letter);
}

static void load_hc_font(void) {
	// Try to load font from a file.
	dat_type* dathandle = open_dat("font", 1);
	chtab_type* chtab = load_sprites_from_file(1000, 1 << 1, 0);
	close_dat(dathandle);
	if (chtab == NULL) {
		// Use built-in font.
		hc_font = load_font_from_data((/*const*/ rawfont_type*)hc_font_data);
	} else {
		hc_font = font_from_sprites(chtab);
		// Mac glyph widths already include the gap between characters.
		hc_font.space_between_chars = hc_font_is_mac() ? 0 : 1;
	}
}

// Like load_sprites_from_file(1000), but without the Mac glyphs.
static chtab_type* load_dos_font_sprites(void) {
	dat_type* dathandle = open_dat("font", 1);
	dat_shpl_type* shpl = (dat_shpl_type*) load_from_opendats_alloc(1000, "pal", NULL, NULL);
	chtab_type* chtab = NULL;
	if (shpl != NULL) {
		int n_images = shpl->n_images;
		size_t alloc_size = sizeof(chtab_type) + sizeof(void*) * n_images;
		chtab = (chtab_type*) malloc(alloc_size);
		memset(chtab, 0, alloc_size);
		chtab->n_images = n_images;
		for (int i = 1; i <= n_images; i++) {
			chtab->images[i - 1] = load_dos_image(1000 + i, &shpl->palette);
		}
		free(shpl);
	}
	close_dat(dathandle);
	return chtab;
}

static font_type dos_font;

// The splash screen and dialogs keep the DOS font (a mod's own, if it has one) when the game uses the Mac one.
font_type* get_dos_font(void) {
	if (!hc_font_is_mac()) return &hc_font;
	if (dos_font.chtab == NULL) {
		chtab_type* chtab = load_dos_font_sprites();
		dos_font = chtab != NULL ? font_from_sprites(chtab) : load_font_from_data((/*const*/ rawfont_type*)hc_font_data);
	}
	return &dos_font;
}

void load_font(void) {
	load_hc_font();

#ifdef USE_MENU
	hc_small_font = load_font_from_data((rawfont_type*)hc_small_font_data);
#endif

}

// data/mac/font has Mac-size glyphs, so the font is reloaded when Mac graphics are switched on or off.
void reload_font(void) {
	if (hc_font.chtab == NULL) return;
	free_chtab(hc_font.chtab);
	load_hc_font();
	if (dos_font.chtab != NULL) {
		free_chtab(dos_font.chtab);
		dos_font.chtab = NULL;
	}
}

// seg009:35C5
int get_char_width(byte character) {
	font_type* font = textstate.ptr_font;
	int width = 0;
	if (character <= font->last_char && character >= font->first_char) {
		image_type* image = font->chtab->images[character - font->first_char];
		if (image != NULL) {
			width += logical_image_width(image); //char_ptrs[character - font->first_char]->width;
			if (width) width += font->space_between_chars;
		}
	}
	return width;
}

// seg009:3E99
int find_linebreak(const char* text, int length, int break_width, int x_align) {
	int curr_char_pos = 0;
	short last_break_pos = 0; // in characters
	short curr_line_width = 0; // in pixels
	const char* text_pos = text;
	while (curr_char_pos < length) {
		curr_line_width += get_char_width(*text_pos);
		if (curr_line_width <= break_width) {
			++curr_char_pos;
			char curr_char = *text_pos;
			text_pos++;
			if (curr_char == '\n') {
				return curr_char_pos;
			}
			if (curr_char == '-' ||
			        (x_align <= 0 && (curr_char == ' ' || *text_pos == ' ')) ||
			        (*text_pos == ' ' && curr_char == ' ')
			   ) {
				// May break here.
				last_break_pos = curr_char_pos;
			}
		} else {
			if (last_break_pos == 0) {
				// If the first word is wider than break_width then break it.
				return curr_char_pos;
			} else {
				// Otherwise break at the last space.
				return last_break_pos;
			}
		}
	}
	return curr_char_pos;
}

// seg009:403F
int get_line_width(const char* text, int length) {
	int width = 0;
	const char* text_pos = text;
	while (--length >= 0) {
		width += get_char_width(*text_pos);
		text_pos++;
	}
	return width;
}

// seg009:3706
int draw_text_character(byte character) {
	//printf("going to do draw_text_character...\n");
	font_type* font = textstate.ptr_font;
	int width = 0;
	if (character <= font->last_char && character >= font->first_char) {
		image_type* image = font->chtab->images[character - font->first_char]; //char_ptrs[character - font->first_char];
		if (image != NULL) {
			int scale = get_render_scale();
			int ypos = textstate.current_y - font->height_above_baseline;
			SDL_Rect glyph_rect = {textstate.current_x * scale, ypos * scale, logical_image_width(image) * scale, logical_image_height(image) * scale};
			begin_text_draw(&glyph_rect);
			method_3_blit_mono(image, textstate.current_x, ypos, textstate.textblit, textstate.textcolor);
			end_text_draw(true);
			width = font->space_between_chars + logical_image_width(image);
		}
	}
	textstate.current_x += width;
	return width;
}

// seg009:377F
int draw_text_line(const char* text, int length) {
	//hide_cursor();
	int width = 0;
	const char* text_pos = text;
	while (--length >= 0) {
		width += draw_text_character(*text_pos);
		text_pos++;
	}
	//show_cursor();
	return width;
}

// seg009:3755
int draw_cstring(const char* string) {
	//hide_cursor();
	int width = 0;
	const char* text_pos = string;
	while ('\0' != *text_pos) {
		width += draw_text_character(*text_pos);
		text_pos++;
	}
	//show_cursor();
	return width;
}

// seg009:3F01
const rect_type* draw_text(const rect_type* rect_ptr, int x_align, int y_align, const char* text, int length) {
	//printf("going to do draw_text()...\n");
	short rect_top;
	short rect_height;
	short rect_width;
	//textinfo_type var_C;
	short num_lines;
	short font_line_distance;
	//hide_cursor();
	//get_textinfo(&var_C);
	set_clip_rect(rect_ptr);
	rect_width = rect_ptr->right - rect_ptr->left;
	rect_top = rect_ptr->top;
	rect_height = rect_ptr->bottom - rect_ptr->top;
	num_lines = 0;
	int rem_length = length;
	const char* line_start = text;
#define MAX_LINES 100
	const char* line_starts[MAX_LINES];
	int line_lengths[MAX_LINES];
	do {
		int line_length = find_linebreak(line_start, rem_length, rect_width, x_align);
		if (line_length == 0) break;
		if (num_lines >= MAX_LINES) {
			//... ERROR!
			printf("draw_text(): Too many lines!\n");
			quit(1);
		}
		line_starts[num_lines] = line_start;
		line_lengths[num_lines] = line_length;
		++num_lines;
		line_start += line_length;
		rem_length -= line_length;
	} while(rem_length);
	font_type* font = textstate.ptr_font;
	font_line_distance = font->height_above_baseline + font->height_below_baseline + font->space_between_lines;
	int text_height = font_line_distance * num_lines - font->space_between_lines;
	int text_top = rect_top;
	if (y_align >= 0) {
		if (y_align <= 0) {
			// middle
			// The +1 is for simulating SHR + ADC/SBB.
			text_top += (rect_height + 1) / 2 - (text_height + 1) / 2;
		} else {
			// bottom
			text_top += rect_height - text_height;
		}
	}
	textstate.current_y = text_top + font->height_above_baseline;
	for (int i = 0; i < num_lines; ++i) {
		const char* line_pos = line_starts[i];
		int line_length = line_lengths[i];
		if (x_align < 0 &&
		        *line_pos == ' ' &&
		        i != 0 &&
		        *(line_pos - 1) != '\n'
		   ) {
			// Skip over space if it's not at the beginning of a line.
			++line_pos;
			--line_length;
			if (line_length != 0 &&
			        *line_pos == ' ' &&
			        *(line_pos - 2) == '.'
			   ) {
				// Skip over second space after point.
				++line_pos;
				--line_length;
			}
		}
		int line_width = get_line_width(line_pos, line_length);
		int text_left = rect_ptr->left;
		if (x_align >= 0) {
			if (x_align <= 0) {
				// center
				text_left += rect_width / 2 - line_width / 2;
			} else {
				// right
				text_left += rect_width - line_width;
			}
		}
		textstate.current_x = text_left;
		//printf("going to draw text line...\n");
		draw_text_line(line_pos, line_length);
		textstate.current_y += font_line_distance;
	}
	reset_clip_rect();
	//set_textinfo(...);
	//show_cursor();
	return rect_ptr;
}

// seg009:3E4F
void show_text(const rect_type* rect_ptr, int x_align, int y_align, const char* text) {
	// stub
	//printf("show_text: %s\n",text);
	draw_text(rect_ptr, x_align, y_align, text, (int)strlen(text));
}

// seg009:04FF
void show_text_with_color(const rect_type* rect_ptr, int x_align, int y_align, const char* text, int color) {
	short saved_textcolor;
	saved_textcolor = textstate.textcolor;
	textstate.textcolor = color;
	show_text(rect_ptr, x_align, y_align, text);
	textstate.textcolor = saved_textcolor;
}

// seg009:3A91
void set_curr_pos(int xpos, int ypos) {
	textstate.current_x = xpos;
	textstate.current_y = ypos;
}

// seg009:145A
void init_copyprot_dialog() {
	copyprot_dialog = make_dialog_info(&dialog_settings, &dialog_rect_1, &dialog_rect_1, NULL);
	copyprot_dialog->peel = read_peel_from_screen(&copyprot_dialog->peel_rect);
}

// seg009:0838
int showmessage(char* text, int arg_4, void* arg_0) {
	word key;
	rect_type rect;
	//font_type* saved_font_ptr;
	//surface_type* old_target;
	//old_target = current_target_surface;
	//current_target_surface = onscreen_surface_;
	// In the disassembly there is some messing with the current_target_surface and font (?)
	// However, this does not seem to be strictly necessary
	if (NULL == offscreen_surface) offscreen_surface = make_offscreen_buffer(&screen_rect); // In case we get an error before there is an offsceen buffer
	method_1_blit_rect(offscreen_surface, onscreen_surface_, &copyprot_dialog->peel_rect, &copyprot_dialog->peel_rect, 0);
	draw_dialog_frame(copyprot_dialog);
	//saved_font_ptr = textstate.ptr_font;
	//saved_font_ptr = current_target_surface->ptr_font;
	//current_target_surface->ptr_font = ptr_font;
	shrink2_rect(&rect, &copyprot_dialog->text_rect, 2, 1);
	font_type* saved_font = textstate.ptr_font;
	textstate.ptr_font = get_dos_font();
	show_text_with_color(&rect, halign_center, valign_middle, text, color_15_brightwhite);
	textstate.ptr_font = saved_font;
	//textstate.ptr_font = saved_font_ptr;
	//current_target_surface->ptr_font = saved_font_ptr;
	clear_kbd_buf();
	do {
		idle();
		key = key_test_quit(); // Press any key to continue...
	} while(key == 0);
	//restore_dialog_peel_2(copyprot_dialog->peel);
	//current_target_surface = old_target;
	need_full_redraw = 1; // lazy: instead of neatly restoring only the relevant part, just redraw the whole screen
	return key;
}

// seg009:08FB
dialog_type* make_dialog_info(dialog_settings_type* settings, rect_type* dialog_rect,
                              rect_type* text_rect, peel_type* dialog_peel) {
	dialog_type* dialog_info;
	dialog_info = malloc(sizeof(dialog_type));
	dialog_info->settings = settings;
	dialog_info->has_peel = 0;
	dialog_info->peel = dialog_peel;
	if (text_rect != NULL)
		dialog_info->text_rect = *text_rect;
	calc_dialog_peel_rect(dialog_info);
	if (text_rect != NULL) {        // does not seem to be quite right; see seg009:0948 (?)
		read_dialog_peel(dialog_info);
	}
	return dialog_info;
}

// seg009:0BE7
void calc_dialog_peel_rect(dialog_type* dialog) {
	dialog_settings_type* settings;
	settings = dialog->settings;
	dialog->peel_rect.left = dialog->text_rect.left - settings->left_border;
	dialog->peel_rect.top = dialog->text_rect.top - settings->top_border;
	dialog->peel_rect.right = dialog->text_rect.right + settings->right_border + settings->shadow_right;
	dialog->peel_rect.bottom = dialog->text_rect.bottom + settings->bottom_border + settings->shadow_bottom;
}

// seg009:0BB0
void read_dialog_peel(dialog_type* dialog) {
	if (dialog->has_peel) {
		if (dialog->peel == NULL) {
			dialog->peel = read_peel_from_screen(&dialog->peel_rect);
		}
		dialog->has_peel = 1;
		draw_dialog_frame(dialog);
	}
}

// seg009:09DE
void draw_dialog_frame(dialog_type* dialog) {
	dialog->settings->method_2_frame(dialog);
}

// A pointer to this function is the first field of dialog_settings (data:2944)
// Perhaps used when replacing a dialog's text with another text (?)
// seg009:096F
void add_dialog_rect(dialog_type* dialog) {
	draw_rect(&dialog->text_rect, color_0_black);
}

// seg009:09F0
void dialog_method_2_frame(dialog_type* dialog) {
	rect_type rect;
	short shadow_right = dialog->settings->shadow_right;
	short shadow_bottom = dialog->settings->shadow_bottom;
	short bottom_border = dialog->settings->bottom_border;
	short outer_border = dialog->settings->outer_border;
	short peel_top = dialog->peel_rect.top;
	short peel_left = dialog->peel_rect.left;
	short peel_bottom = dialog->peel_rect.bottom;
	short peel_right = dialog->peel_rect.right;
	short text_top = dialog->text_rect.top;
	short text_left = dialog->text_rect.left;
	short text_bottom = dialog->text_rect.bottom;
	short text_right = dialog->text_rect.right;
	// Draw outer border
	rect = (rect_type) {
		peel_top, peel_left, peel_bottom - shadow_bottom, peel_right - shadow_right
	};
	draw_rect(&rect, color_0_black);
	// Draw shadow (right)
	rect = (rect_type) {
		text_top, peel_right - shadow_right, peel_bottom, peel_right
	};
	draw_rect(&rect, get_text_color(0, color_8_darkgray /*dialog's shadow*/, 0));
	// Draw shadow (bottom)
	rect = (rect_type) {
		peel_bottom - shadow_bottom, text_left, peel_bottom, peel_right
	};
	draw_rect(&rect, get_text_color(0, color_8_darkgray /*dialog's shadow*/, 0));
	// Draw inner border (left)
	rect = (rect_type) {
		peel_top + outer_border, peel_left + outer_border, text_bottom, text_left
	};
	draw_rect(&rect, color_15_brightwhite);
	// Draw inner border (top)
	rect = (rect_type) {
		peel_top + outer_border, text_left, text_top, text_right + dialog->settings->right_border - outer_border
	};
	draw_rect(&rect, color_15_brightwhite);
	// Draw inner border (right)
	rect.top = text_top;
	rect.left =  text_right;
	rect.bottom = text_bottom + bottom_border - outer_border;           // (rect.right stays the same)
	draw_rect(&rect, color_15_brightwhite);
	// Draw inner border (bottom)
	rect = (rect_type) {
		text_bottom, peel_left + outer_border, text_bottom + bottom_border - outer_border, text_right
	};
	draw_rect(&rect, color_15_brightwhite);
}

// seg009:0C44
void show_dialog(const char* text) {
	char string[256];
	snprintf(string, sizeof(string), "%s\n\nPress any key to continue.", text);
	showmessage(string, 1, &key_test_quit);
}

// seg009:0791
int get_text_center_y(const rect_type* rect) {
	const font_type* font;
	short empty_height; // height of empty space above+below the line of text
	font = textstate.ptr_font;
	empty_height = rect->bottom - font->height_above_baseline - font->height_below_baseline - rect->top;
	return ((empty_height - empty_height % 2) >> 1) + font->height_above_baseline + empty_height % 2 + rect->top;
}

// seg009:3E77
int get_cstring_width(const char* text) {
	int width = 0;
	const char* text_pos = text;
	char curr_char;
	while ('\0' != (curr_char = *text_pos)) {
		text_pos++;
		width += get_char_width(curr_char);
	}
	return width;
}

// seg009:0767
void draw_text_cursor(int xpos, int ypos, int color) {
	set_curr_pos(xpos, ypos);
	/*current_target_surface->*/textstate.textcolor = color;
	draw_text_character('_');
	//restore_curr_color();
	textstate.textcolor = 15;
}

// seg009:053C
int input_str(const rect_type* rect, char* buffer, int max_length, const char* initial, int has_initial, int arg_4, int color, int bgcolor) {
	// Display the screen keyboard if supported.
	//SDL_SetHint(SDL_HINT_IME_SHOW_UI, "1");
	SDL_Rect sdlrect;
	rect_to_sdlrect(rect, &sdlrect);
	SDL_SetTextInputArea(window_, &sdlrect, 0);
	SDL_StartTextInput(window_);

	word key;
	short current_xpos;
	short length = 0;
	short cursor_visible = 0;
	draw_rect(rect, bgcolor);
	short init_length = strlen(initial);
	if (has_initial) {
		strcpy(buffer, initial);
		length = init_length;
	}
	current_xpos = rect->left + arg_4;
	short ypos = get_text_center_y(rect);
	set_curr_pos(current_xpos, ypos);
	/*current_target_surface->*/textstate.textcolor = color;
	draw_cstring(initial);
	//restore_curr_pos?();
	current_xpos += get_cstring_width(initial) + (init_length != 0) * arg_4;
	do {
		key = 0;
		do {
			if (cursor_visible) {
				draw_text_cursor(current_xpos, ypos, color);
			} else {
				draw_text_cursor(current_xpos, ypos, bgcolor);
			}
			cursor_visible = !cursor_visible;
			start_timer(timer_0, 6);
			if (key) {
				if (cursor_visible) {
					draw_text_cursor(current_xpos, ypos, color);
					cursor_visible = !cursor_visible;
				}
				if (key == SDL_SCANCODE_RETURN) { // Enter
					buffer[length] = 0;
					SDL_StopTextInput(window_);
					return length;
				} else break;
			}
			while (!has_timer_stopped(timer_0) && (key = key_test_quit()) == 0) idle();
		} while (1);
		// Only use the printable ASCII chars (UTF-8 encoding)
		char entered_char = last_text_input <= 0x7E ? last_text_input : 0;
		clear_kbd_buf();

		if (key == SDL_SCANCODE_ESCAPE) { // Esc
			draw_rect(rect, bgcolor);
			buffer[0] = 0;
			SDL_StopTextInput(window_);
			return -1;
		}
		if (length != 0 && (key == SDL_SCANCODE_BACKSPACE ||
		                    key == SDL_SCANCODE_DELETE)) { // Backspace, Delete
			--length;
			draw_text_cursor(current_xpos, ypos, bgcolor);
			current_xpos -= get_char_width(buffer[length]);
			set_curr_pos(current_xpos, ypos);
			/*current_target_surface->*/textstate.textcolor = bgcolor;
			draw_text_character(buffer[length]);
			//restore_curr_pos?();
			draw_text_cursor(current_xpos, ypos, color);
		} else if (entered_char >= 0x20 && entered_char <= 0x7E && length < max_length) {
			// Would the new character make the cursor go past the right side of the rect?
			if (get_char_width('_') + get_char_width(entered_char) + current_xpos < rect->right) {
				draw_text_cursor(current_xpos, ypos, bgcolor);
				set_curr_pos(current_xpos, ypos);
				/*current_target_surface->*/textstate.textcolor = color;
				buffer[length] = entered_char;
				length++;
				current_xpos += draw_text_character(entered_char);
			}
		}
	} while(1);
}

#else // USE_TEXT

// seg009:3706
int draw_text_character(byte character) {
	// stub
	printf("draw_text_character: %c\n", character);
	return 0;
}

// seg009:3E4F
void show_text(const rect_type* rect_ptr, int x_align, int y_align, const char* text) {
	// stub
	printf("show_text: %s\n", text);
}

// seg009:04FF
void show_text_with_color(const rect_type* rect_ptr, int x_align, int y_align, const char* text, int color) {
	//short saved_textcolor;
	//saved_textcolor = textstate.textcolor;
	//textstate.textcolor = color;
	show_text(rect_ptr, x_align, y_align, text);
	//textstate.textcolor = saved_textcolor;
}

// seg009:3A91
void set_curr_pos(int xpos, int ypos) {
	// stub
}

// seg009:0C44
void show_dialog(const char* text) {
	// stub
	puts(text);
}

// seg009:053C
int input_str(const rect_type* rect, char* buffer, int max_length, const char* initial, int has_initial, int arg_4, int color, int bgcolor) {
	// stub
	strncpy(buffer, "dummy input text", max_length);
	return strlen(buffer);
}

int showmessage(char* text, int arg_4, void* arg_0) {
	// stub
	puts(text);
	return 0;
}

void init_copyprot_dialog() {
	// stub
}

void draw_dialog_frame(dialog_type* dialog) {
	// stub
}

void add_dialog_rect(dialog_type* dialog) {
	// stub
}

void dialog_method_2_frame(dialog_type* dialog) {
	// stub
}

#endif // USE_TEXT

// seg009:37E8
void draw_rect(const rect_type* rect, int color) {
	method_5_rect(rect, blitters_0_no_transp, color);
}

// seg009:3985
surface_type* rect_sthg(surface_type* surface, const rect_type* rect) {
	// stub
	return surface;
}

// seg009:39CE
rect_type* shrink2_rect(rect_type* target_rect, const rect_type* source_rect, int delta_x, int delta_y) {
	target_rect->top    = source_rect->top    + delta_y;
	target_rect->left   = source_rect->left   + delta_x;
	target_rect->bottom = source_rect->bottom - delta_y;
	target_rect->right  = source_rect->right  - delta_x;
	return target_rect;
}

// seg009:3BBA
void restore_peel(peel_type* peel_ptr) {
	//printf("restoring peel at (x=%d, y=%d)\n", peel_ptr.rect.left, peel_ptr.rect.top); // debug
	method_6_blit_img_to_scr(peel_ptr->peel, peel_ptr->rect.left, peel_ptr->rect.top, /*0x10*/0);
	free_peel(peel_ptr);
	//SDL_DestroySurface(peel_ptr.peel);
}

// seg009:3BE9
peel_type* read_peel_from_screen(const rect_type* rect) {
	// stub
	peel_type* result = calloc(1, sizeof(peel_type));
	//memset(&result, 0, sizeof(result));
	result->rect = *rect;
	int scale = get_render_scale();
#ifndef USE_ALPHA
	SDL_Surface* peel_surface = SDL_CreateSurface((rect->right - rect->left) * scale, (rect->bottom - rect->top) * scale, SURFACE_FORMAT_24BPP);
#else
	SDL_Surface* peel_surface = SDL_CreateSurface((rect->right - rect->left) * scale, (rect->bottom - rect->top) * scale, SURFACE_FORMAT_32BPP);
#endif
	if (peel_surface == NULL) {
		sdlperror("read_peel_from_screen: SDL_CreateRGBSurface");
		quit(1);
	}
	mark_native_resolution_image(peel_surface);
	if (get_color_numbers(current_target_surface) != NULL) add_color_numbers(peel_surface);
	result->peel = peel_surface;
	rect_type target_rect = {0, 0, rect->right - rect->left, rect->bottom - rect->top};
	method_1_blit_rect(result->peel, current_target_surface, &target_rect, rect, 0);
	return result;
}

// seg009:3D95
int intersect_rect(rect_type* output, const rect_type* input1, const rect_type* input2) {
	short left = MAX(input1->left, input2->left);
	short right = MIN(input1->right, input2->right);
	if (left < right) {
		output->left = left;
		output->right = right;
		short top = MAX(input1->top, input2->top);
		short bottom = MIN(input1->bottom, input2->bottom);
		if (top < bottom) {
			output->top = top;
			output->bottom = bottom;
			return 1;
		}
	}
	memset(output, 0, sizeof(rect_type));
	return 0;
}

// seg009:4063
rect_type* union_rect(rect_type* output, const rect_type* input1, const rect_type* input2) {
	short top = MIN(input1->top, input2->top);
	short left = MIN(input1->left, input2->left);
	short bottom = MAX(input1->bottom, input2->bottom);
	short right = MAX(input1->right, input2->right);
	output->top = top;
	output->left = left;
	output->bottom = bottom;
	output->right = right;
	return output;
}

enum userevents {
	userevent_SOUND,
	userevent_TIMER,
};

short speaker_playing = 0;
short digi_playing = 0;
short midi_playing = 0;
short ogg_playing = 0;

// The currently playing sound buffer for the PC speaker.
speaker_type* current_speaker_sound;
// Index for which note is currently playing.
int speaker_note_index;
// Tracks how long the last (partially played) speaker note has been playing (for the audio callback).
int current_speaker_note_samples_already_emitted;

// The properties of the audio device.
SDL_AudioSpec* digi_audiospec = NULL;
// SDL3 audio stream handle.
SDL_AudioStream* digi_audio_stream = NULL;

void speaker_sound_stop(void) {
	if (!speaker_playing) return;
	SDL_LockAudioStream(digi_audio_stream);
	speaker_playing = 0;
	current_speaker_sound = NULL;
	speaker_note_index = 0;
	current_speaker_note_samples_already_emitted = 0;
	SDL_UnlockAudioStream(digi_audio_stream);
}

// The current buffer, holds the resampled sound data.
byte* digi_buffer = NULL;
// The current position in digi_buffer.
byte* digi_remaining_pos = NULL;
// The remaining length.
int digi_remaining_length = 0;
// The full length of digi_buffer, used to rewind for seamless looping (see digi_callback()).
int digi_buffer_length = 0;

void stop_digi(void) {
//	SDL_PauseAudio(1);
	if (!digi_playing) return;
	SDL_LockAudioStream(digi_audio_stream);
	digi_playing = 0;
	/*
	//	if (SDL_GetAudioStatus() == SDL_AUDIO_PLAYING) {
		SDL_PauseAudio(1);
		SDL_CloseAudio();
	//	}
	if (digi_audiospec != NULL) {
		free(digi_audiospec);
		digi_audiospec = NULL;
	}
	*/
	digi_buffer = NULL;
	digi_remaining_length = 0;
	digi_remaining_pos = NULL;
	SDL_UnlockAudioStream(digi_audio_stream);
}

// Decoder for the currently playing OGG sound. (This also holds the playback position.)
stb_vorbis* ogg_decoder;

void stop_ogg(void) {
	// The stray pause causes gaps in audio playback.
	// SDL_PauseAudio(1);
	if (!ogg_playing) return;
	ogg_playing = 0;
	SDL_LockAudioStream(digi_audio_stream);
	ogg_decoder = NULL;
	SDL_UnlockAudioStream(digi_audio_stream);
}

// seg009:7214
void stop_sounds() {
	// stub
	waiting_sound = -1;
	stop_digi();
	stop_midi();
	speaker_sound_stop();
	stop_ogg();
}

short square_wave_state = 4000; // If the amplitude is too high, the speaker sounds will be really loud!
float square_wave_samples_since_last_flip;

void generate_square_wave(byte* stream, float note_freq, int samples) {
	int channels = digi_audiospec->channels;
	float half_period_in_samples = (digi_audiospec->freq / note_freq) * 0.5f;

	int samples_left = samples;
	while (samples_left > 0) {
		if (square_wave_samples_since_last_flip > half_period_in_samples) {
			// Produce a square wave by flipping the signal.
			square_wave_state = ~square_wave_state;
			// Note(Falcury): not completely sure that this is the right way to prevent glitches in the sound...
			// Because I can still hear some hiccups, e.g. in the music. Especially when switching between notes.
			square_wave_samples_since_last_flip -= half_period_in_samples;
		} else {
			int samples_until_next_flip = (int)(half_period_in_samples - square_wave_samples_since_last_flip);
			++samples_until_next_flip; // round up.

			int samples_to_emit = MIN(samples_until_next_flip, samples_left);
			for (int i = 0; i < samples_to_emit * channels; ++i) {
				*(short*)stream = square_wave_state;
				stream += sizeof(short);
			}
			samples_left -= samples_to_emit;
			square_wave_samples_since_last_flip += samples_to_emit;
		}
	}
}

void speaker_callback(void* userdata, Uint8* stream, int len) {
	int output_channels = digi_audiospec->channels;
	int bytes_per_sample = sizeof(short) * output_channels;
	int samples_requested = len / bytes_per_sample;

	if (current_speaker_sound == NULL) return;
	word tempo = SDL_Swap16LE(current_speaker_sound->tempo);

	int total_samples_left = samples_requested;
	while (total_samples_left > 0) {
		note_type* note = current_speaker_sound->notes + speaker_note_index;
		if (SDL_Swap16LE(note->frequency) == 0x12 /*end*/) {
			speaker_playing = 0;
			current_speaker_sound = NULL;
			speaker_note_index = 0;
			SDL_Event event;
			memset(&event, 0, sizeof(event));
			event.type = SDL_EVENT_USER;
			event.user.code = userevent_SOUND;
			SDL_PushEvent(&event);
			return;
		}

		int note_length_in_samples = (note->length * digi_audiospec->freq) / tempo;
		int note_samples_to_emit = MIN(note_length_in_samples - current_speaker_note_samples_already_emitted, total_samples_left);
		total_samples_left -= note_samples_to_emit;
		size_t copy_len = (size_t)note_samples_to_emit * bytes_per_sample;
		if (SDL_Swap16LE(note->frequency) <= 0x01 /*rest*/) {
			memset(stream, 0, copy_len);
		} else {
			generate_square_wave(stream, (float)SDL_Swap16LE(note->frequency), note_samples_to_emit);
		}
		stream += copy_len;

		int note_samples_emitted = current_speaker_note_samples_already_emitted + note_samples_to_emit;
		if (note_samples_emitted < note_length_in_samples) {
			current_speaker_note_samples_already_emitted += note_samples_to_emit;
		} else {
			++speaker_note_index;
			current_speaker_note_samples_already_emitted = 0;
		}
	}
}

// seg009:7640
void play_speaker_sound(sound_buffer_type* buffer) {
	speaker_sound_stop();
	stop_sounds();
	current_speaker_sound = &buffer->speaker;
	speaker_note_index = 0;
	speaker_playing = 1;
	SDL_ResumeAudioStreamDevice(digi_audio_stream);
}

// Looping sounds break up due to added silence and amplitude mismatch
// between the start and the end of the sound.
byte sound_looping[] = {
	0, // sound_0_fell_to_death
	0, // sound_1_falling
	0, // sound_2_tile_crashing
	0, // sound_3_button_pressed
	0, // sound_4_gate_closing
	0, // sound_5_gate_opening
	0, // sound_6_gate_closing_fast
	0, // sound_7_gate_stop
	0, // sound_8_bumped
	0, // sound_9_grab
	0, // sound_10_sword_vs_sword
	0, // sound_11_sword_moving
	0, // sound_12_guard_hurt
	0, // sound_13_kid_hurt
	0, // sound_14_leveldoor_closing
	1, // sound_15_leveldoor_sliding
	0, // sound_16_medium_land
	0, // sound_17_soft_land
	0, // sound_18_drink
	0, // sound_19_draw_sword
	0, // sound_20_loose_shake_1
	0, // sound_21_loose_shake_2
	0, // sound_22_loose_shake_3
	0, // sound_23_footstep
	0, // sound_24_death_regular
	0, // sound_25_presentation
	0, // sound_26_embrace
	0, // sound_27_cutscene_2_4_6_12
	0, // sound_28_death_in_fight
	0, // sound_29_meet_Jaffar
	0, // sound_30_big_potion
	0, // sound_31
	0, // sound_32_shadow_music
	0, // sound_33_small_potion
	0, // sound_34
	0, // sound_35_cutscene_8_9
	0, // sound_36_out_of_time
	0, // sound_37_victory
	0, // sound_38_blink
	0, // sound_39_low_weight
	0, // sound_40_cutscene_12_short_time
	0, // sound_41_end_level_music
	0, // sound_42
	0, // sound_43_victory_Jaffar
	0, // sound_44_skel_alive
	0, // sound_45_jump_through_mirror
	0, // sound_46_chomped
	0, // sound_47_chomper
	0, // sound_48_spiked
	0, // sound_49_spikes
	0, // sound_50_story_2_princess
	0, // sound_51_princess_door_opening
	0, // sound_52_story_4_Jaffar_leaves
	0, // sound_53_story_3_Jaffar_comes
	0, // sound_54_intro_music
	0, // sound_55_story_1_absence
	0, // sound_56_ending_music
	0
};

void digi_callback(void* userdata, Uint8* stream, int len) {
	int bytes_written = 0;
	// Loop in case the rewind below wraps the buffer more than once within a single callback.
	while (bytes_written < len) {
		// Don't go over the end of either the input or the output buffer.
		size_t copy_len = MIN(len - bytes_written, digi_remaining_length);
		if (is_sound_on) {
#ifdef USE_POSITIONAL_STEREO
			if (digi_audiospec->channels == 2) {
				int frames = (int)(copy_len / (2 * sizeof(short)));
				place_digi_samples((short*)(stream + bytes_written), (const short*)digi_remaining_pos, frames);
			} else
#endif
			memcpy(stream + bytes_written, digi_remaining_pos, copy_len);
		} else {
			// If sound is off: Mute the sound but keep track of where we are.
			memset(stream + bytes_written, 0, copy_len);
		}
		digi_remaining_length -= copy_len;
		digi_remaining_pos += copy_len;
		bytes_written += copy_len;

		if (digi_remaining_length == 0) {
			if (digi_playing && !sound_interruptible[current_sound] && sound_looping[current_sound] && digi_buffer_length > 0) {
				digi_remaining_pos = digi_buffer;
				digi_remaining_length = digi_buffer_length;
				continue;
			}
			// The sound ended (and isn't looping): pad the rest with silence, push an event.
			memset(stream + bytes_written, 0, len - bytes_written);
			if (digi_playing) {
				SDL_Event event;
				memset(&event, 0, sizeof(event));
				event.type = SDL_EVENT_USER;
				event.user.code = userevent_SOUND;
				digi_playing = 0;
				SDL_PushEvent(&event);
			}
			break;
		}
	}
}

void ogg_callback(void* userdata, Uint8* stream, int len) {
	int output_channels = digi_audiospec->channels;
	int bytes_per_sample = sizeof(short) * output_channels;
	int samples_requested = len / bytes_per_sample;

	int samples_filled;
	if (is_sound_on) {
		samples_filled = stb_vorbis_get_samples_short_interleaved(ogg_decoder, output_channels,
		                 (short*) stream, len / sizeof(short));
		if (samples_filled < samples_requested) {
			// In case the sound does not fill the buffer: fill the rest of the buffer with silence.
			int bytes_filled = samples_filled * bytes_per_sample;
			int remaining_bytes = (samples_requested - samples_filled) * bytes_per_sample;
			memset(stream + bytes_filled, 0, remaining_bytes);
		}
	} else {
		// If sound is off: Mute the sound, but keep track of where we are.
		memset(stream, 0, len);
		// Let the decoder run normally (to advance the position), but discard the result.
		byte* discarded_samples = alloca(len);
		samples_filled = stb_vorbis_get_samples_short_interleaved(ogg_decoder, output_channels,
		                 (short*) discarded_samples, len / sizeof(short));
	}
	// Push an event if the sound has ended.
	if (samples_filled == 0) {
		//printf("ogg_callback(): sound ended\n");
		SDL_Event event;
		memset(&event, 0, sizeof(event));
		event.type = SDL_EVENT_USER;
		event.user.code = userevent_SOUND;
		ogg_playing = 0;
		SDL_PushEvent(&event);
	}
}

#ifdef USE_FAST_FORWARD
int audio_speed = 1; // =1 normally, >1 during fast forwarding
#endif

void audio_callback(void* userdata, Uint8* stream_orig, int len_orig) {

	Uint8* stream;
	int len;
#ifdef USE_FAST_FORWARD
	if (audio_speed > 1) {
		len = len_orig * audio_speed;
		stream = malloc(len);
	} else
#endif
	{
		len = len_orig;
		stream = stream_orig;
	}

	memset(stream, 0, len);
	if (digi_playing) {
		digi_callback(userdata, stream, len);
	} else if (speaker_playing) {
		speaker_callback(userdata, stream, len);
	}
	// Note: music sounds and digi sounds are allowed to play simultaneously (will be blended together)
	// I.e., digi sounds and music will not cut each other short.
	if (midi_playing) {
		midi_callback(userdata, stream, len);
	} else {
		if (ogg_playing) {
			ogg_callback(userdata, stream, len);
		}
		mt32_tail_callback(stream, len); // the MT-32 ringing out after a song; nothing otherwise
	}

#ifdef USE_FAST_FORWARD
	if (audio_speed > 1) {

#ifdef FAST_FORWARD_MUTE
		memset(stream_orig, 0, len_orig);
#else
#ifdef FAST_FORWARD_RESAMPLE_SOUND
		SDL_AudioSpec src_spec = { .format = digi_audiospec->format, .channels = digi_audiospec->channels, .freq = digi_audiospec->freq * audio_speed };
		SDL_AudioSpec dst_spec = { .format = digi_audiospec->format, .channels = digi_audiospec->channels, .freq = digi_audiospec->freq };
		Uint8* converted = NULL;
		int converted_len = 0;
		if (SDL_ConvertAudioSamples(&src_spec, stream, len, &dst_spec, &converted, &converted_len)) {
			memcpy(stream_orig, converted, MIN(converted_len, len_orig));
			SDL_free(converted);
		} else {
			memcpy(stream_orig, stream, len_orig);
		}
#else
		// Hack: use the beginning of the buffer instead of resampling.
		memcpy(stream_orig, stream, len_orig);
#endif
#endif

		free(stream);
	}
#endif

}

// SDL3 audio callback: feeds audio_callback output into the stream.
static void audio_callback_sdl3(void* userdata, SDL_AudioStream* stream, int additional_amount, int total_amount) {
	Uint8* buf = (Uint8*)alloca(additional_amount);
	audio_callback(userdata, buf, additional_amount);
	SDL_PutAudioStreamData(stream, buf, additional_amount);
}

int digi_unavailable = 0;
void init_digi() {
	if (digi_unavailable) return;
	if (digi_audiospec != NULL) return;

	static SDL_AudioSpec spec;
	spec.freq     = DIGI_SAMPLE_RATE;
	spec.format   = SDL_AUDIO_S16;
	spec.channels = 2;
	digi_audiospec = &spec;

	digi_audio_stream = SDL_OpenAudioDeviceStream(
	                        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, digi_audiospec,
	                        audio_callback_sdl3, NULL);
	if (digi_audio_stream == NULL) {
		sdlperror("init_digi: SDL_OpenAudioDeviceStream");
		digi_unavailable = 1;
		digi_audiospec = NULL;
		return;
	}
	SDL_ResumeAudioStreamDevice(digi_audio_stream);
}

const int sound_channel = 0;
const int max_sound_id = 58;

void load_sound_names() {
	const char* names_path = locate_file("data/music/names.txt");
	if (sound_names != NULL) return;
	FILE* fp = fopen(names_path, "rt");
	if (fp == NULL) return;
	sound_names = (char**) calloc(sizeof(char*) * max_sound_id, 1);
	while (!feof(fp)) {
		int index;
		char name[POP_MAX_PATH];
		if (fscanf(fp, "%d=%255s\n", &index, /*sizeof(name)-1,*/ name) != 2) {
			perror(names_path);
			continue;
		}
		//if (feof(fp)) break;
		//printf("sound_names[%d] = %s\n",index,name);
		if (index >= 0 && index < max_sound_id) {
			sound_names[index] = strdup(name);
		}
	}
	fclose(fp);
}

char* sound_name(int index) {
	if (sound_names != NULL && index >= 0 && index < max_sound_id) {
		return sound_names[index];
	} else {
		return NULL;
	}
}

sound_buffer_type* convert_digi_sound(sound_buffer_type* digi_buffer, int index);

sound_buffer_type* load_sound(int index) {
	sound_buffer_type* result = NULL;
	//printf("load_sound(%d)\n", index);
	init_digi();
	if (enable_music && !digi_unavailable && result == NULL && index >= 0 && index < max_sound_id) {
		//printf("Trying to load from music folder\n");

		//load_sound_names();  // Moved to load_sounds()
		if (sound_names != NULL && sound_name(index) != NULL) {
			//printf("Loading from music folder\n");
			do {
				FILE* fp = NULL;
				char filename[POP_MAX_PATH];
				if (!skip_mod_data_files) {
					// before checking the root directory, first try mods/MODNAME/
					snprintf_check(filename, sizeof(filename), "%s/music/%s.ogg", mod_data_path, sound_name(index));
					fp = fopen(filename, "rb");
				}
				if (fp == NULL && !skip_normal_data_files) {
					snprintf_check(filename, sizeof(filename), "data/music/%s.ogg", sound_name(index));
					fp = fopen(locate_file(filename), "rb");
				}
				if (fp == NULL) {
					break;
				}
				// Read the entire file (undecoded) into memory.
				struct stat info;
				if (fstat(fileno(fp), &info))
					break;
				size_t file_size = (size_t) MAX(0, info.st_size);
				byte* file_contents = malloc(file_size);
				if (fread(file_contents, 1, file_size, fp) != file_size) {
					free(file_contents);
					fclose(fp);
					break;
				}
				fclose(fp);

				// Decoding the entire file immediately would make the loading time much longer.
				// However, we can also create the decoder now, and only use it when we are actually playing the file.
				// (In the audio callback, we'll decode chunks of samples to the output stream, as needed).
				int error = 0;
				stb_vorbis* decoder = stb_vorbis_open_memory(file_contents, (int)file_size, &error, NULL);
				if (decoder == NULL) {
					printf("Error %d when creating decoder from file \"%s\"!\n", error, filename);
					free(file_contents);
					break;
				}
				result = malloc(sizeof(sound_buffer_type));
				result->type = sound_ogg;
				result->ogg.total_length = stb_vorbis_stream_length_in_samples(decoder) * sizeof(short);
				result->ogg.file_contents = file_contents; // Remember in case we want to free the sound later.
				result->ogg.decoder = decoder;
			} while(0); // do once (breakable block)
		} else {
			//printf("sound_names = %p\n", sound_names);
			//printf("sound_names[%d] = %p\n", index, sound_name(index));
		}
	}
	if (result == NULL) {
		//printf("Trying to load from DAT\n");
		int size = 0;
		result = (sound_buffer_type*) load_from_opendats_alloc(index + 10000, "bin", NULL, &size);
		if (result != NULL && (result->type & 7) == sound_midi && !midi_chunks_fit((const byte*) result, size)) {
			printf("MIDI sound %d is truncated or malformed\n", index);
			free(result);
			result = NULL;
		}
	}
	if (result != NULL && (result->type & 7) == sound_digi) {
		sound_buffer_type* converted = convert_digi_sound(result, index);
		free(result);
		result = converted;
	}
	if (result == NULL && !skip_normal_data_files) {
		fprintf(stderr, "Failed to load sound %d '%s'\n", index, sound_name(index));
	}
	return result;
}

void play_ogg_sound(sound_buffer_type* buffer, double sound_pos) {
	init_digi();
	if (digi_unavailable) return;
	stop_sounds();

	// Need to rewind the music, or else the decoder might continue where it left off, the last time this sound played.
	stb_vorbis_seek_start(buffer->ogg.decoder);
	int64_t start_sample = (int64_t)(sound_pos * digi_audiospec->freq);
	if (start_sample > 0 && start_sample < stb_vorbis_stream_length_in_samples(buffer->ogg.decoder)) {
		stb_vorbis_seek(buffer->ogg.decoder, (unsigned int)start_sample);
	}

	SDL_LockAudioStream(digi_audio_stream);
	ogg_decoder = buffer->ogg.decoder;
	SDL_UnlockAudioStream(digi_audio_stream);
	SDL_ResumeAudioStreamDevice(digi_audio_stream);

	ogg_playing = 1;
}

int wave_version = -1;

typedef struct waveinfo_type {
	int sample_rate, sample_size, sample_count;
	byte* samples;
} waveinfo_type;

bool determine_wave_version(sound_buffer_type* buffer, waveinfo_type* waveinfo) {
	int version = wave_version;
	if (version == -1) {
		// Determine the version of the wave data.
		version = 0;
		if (buffer->digi.sample_size == 8) version += 1;
		if (buffer->digi_new.sample_size == 8) version += 2;
		if (version == 1 || version == 2) wave_version = version;
	}

	switch (version) {
		case 1: // 1.0 and 1.1
			waveinfo->sample_rate = SDL_Swap16LE(buffer->digi.sample_rate);
			waveinfo->sample_size = buffer->digi.sample_size;
			waveinfo->sample_count = SDL_Swap16LE(buffer->digi.sample_count);
			waveinfo->samples = buffer->digi.samples;
			return true;
		case 2: // 1.3 and 1.4 (and PoP2)
			waveinfo->sample_rate = SDL_Swap16LE(buffer->digi_new.sample_rate);
			waveinfo->sample_size = buffer->digi_new.sample_size;
			waveinfo->sample_count = SDL_Swap16LE(buffer->digi_new.sample_count);
			waveinfo->samples = buffer->digi_new.samples;
			return true;
		case 3: // ambiguous
			printf("Warning: Ambiguous wave version.\n");
			return false;
		default: // case 0, unknown
			printf("Warning: Can't determine wave version.\n");
			return false;
	}
}

void declick_digi_buffer_edges(sound_buffer_type* converted_buffer, int frame_count) {
	int channels = digi_audiospec->channels;
	int fade_frames = MIN(frame_count / 2, digi_audiospec->freq / 200);
	if (fade_frames == 0) {
		return;
	}
	short* samples = converted_buffer->converted.samples;
	for (int i = 0; i < fade_frames; ++i) {
		float ramp = (float)i / fade_frames; // 0 (silence) .. 1 (original)
		int j = frame_count - 1 - i;
		for (int channel = 0; channel < channels; ++channel) {
			samples[i * channels + channel] = (short)(samples[i * channels + channel] * ramp);
			samples[j * channels + channel] = (short)(samples[j * channels + channel] * ramp);
		}
	}
}

sound_buffer_type* convert_digi_sound(sound_buffer_type* digi_buffer, int index) {
	init_digi();
	if (digi_unavailable) return NULL;

	waveinfo_type waveinfo;
	if (false == determine_wave_version(digi_buffer, &waveinfo)) return NULL;

	float freq_ratio = (float)waveinfo.sample_rate / (float)digi_audiospec->freq;

	int source_length = waveinfo.sample_count;
	int expanded_frames = (int)((int64_t)source_length * digi_audiospec->freq / waveinfo.sample_rate);
	int expanded_length = expanded_frames * digi_audiospec->channels * sizeof(short);

	// Allocate struct.
	sound_buffer_type* converted_buffer = malloc(sizeof(sound_buffer_type));
	if (!converted_buffer) return NULL;

	converted_buffer->type = sound_digi_converted;
	converted_buffer->converted.length = expanded_length;

	// Allocate sample data.
	short* dest = malloc(expanded_length);
	if (!dest) {
		free(converted_buffer);
		return NULL;
	}
	converted_buffer->converted.samples = dest;

	byte* source = waveinfo.samples;

	for (int i = 0; i < expanded_frames; ++i) {
		float src_frame_float = i * freq_ratio;
		int src_frame_0 = (int) src_frame_float; // truncation

		int sample_0 = (source[src_frame_0] | (source[src_frame_0] << 8)) - 32768;
		short interpolated_sample;

		if (src_frame_0 >= waveinfo.sample_count - 1) {
			interpolated_sample = (short)sample_0;
		} else {
			int src_frame_1 = src_frame_0 + 1;
			float alpha = src_frame_float - src_frame_0;
			int sample_1 = (source[src_frame_1] | (source[src_frame_1] << 8)) - 32768;
			interpolated_sample = (short)((1.0f - alpha) * sample_0 + alpha * sample_1);
		}

		for (int channel = 0; channel < digi_audiospec->channels; ++channel) {
			*dest++ = interpolated_sample;
		}
	}

	if (sound_looping[index]) {
		declick_digi_buffer_edges(converted_buffer, expanded_frames);
	}

	return converted_buffer;
}

// seg009:74F0
void play_digi_sound(sound_buffer_type* buffer) {
	//if (!is_sound_on) return;
	init_digi();
	if (digi_unavailable) return;
	stop_digi();
//	stop_sounds();
	//printf("play_digi_sound(): called\n");
	if ((buffer->type & 7) != sound_digi_converted) {
		printf("Tried to play unconverted digi sound.\n");
		return;
	}
	SDL_LockAudioStream(digi_audio_stream);
	digi_buffer = (byte*) buffer->converted.samples;
	digi_buffer_length = buffer->converted.length;
	digi_playing = 1;
	digi_remaining_length = buffer->converted.length;
	digi_remaining_pos = digi_buffer;
#ifdef USE_POSITIONAL_STEREO
	start_digi_place();
#endif
	SDL_UnlockAudioStream(digi_audio_stream);
	SDL_ResumeAudioStreamDevice(digi_audio_stream);
}

void free_sound(sound_buffer_type* buffer) {
	if (buffer == NULL) return;
	if (buffer->type == sound_ogg) {
		stb_vorbis_close(buffer->ogg.decoder);
		free(buffer->ogg.file_contents);
	} else if ((buffer->type & 7) == sound_digi_converted) {
		free(buffer->converted.samples);
		buffer->converted.samples = NULL;
	}

	free(buffer);
}

// seg009:7220
void play_sound_from_buffer(sound_buffer_type* buffer) {
	play_sound_from_buffer_at(buffer, 0);
}

// sound_pos: where to start, in seconds. Only music (MIDI and OGG) can start partway.
void play_sound_from_buffer_at(sound_buffer_type* buffer, double sound_pos) {

#ifdef USE_REPLAY
	if (replaying && skipping_replay) return;
#endif

	// stub
	if (buffer == NULL) {
		printf("Tried to play NULL sound.\n");
		//quit(1);
		return;
	}
	switch (buffer->type & 7) {
		case sound_speaker:
			play_speaker_sound(buffer);
			break;
		case sound_digi_converted:
		case sound_digi:
			play_digi_sound(buffer);
			break;
		case sound_midi:
			play_midi_sound(buffer, sound_pos);
			break;
		case sound_ogg:
			play_ogg_sound(buffer, sound_pos);
			break;
		default:
			printf("Tried to play unimplemented sound type %d.\n", buffer->type);
			quit(1);
			break;
	}
}

void turn_music_on_off(byte new_state) {
	enable_music = new_state;
	turn_sound_on_off(is_sound_on);
}

// seg009:7273
void turn_sound_on_off(byte new_state) {
	// stub
	is_sound_on = new_state;
	//if (!is_sound_on) stop_sounds();
}

// seg009:7299
int check_sound_playing() {
	return speaker_playing || digi_playing || midi_playing || ogg_playing;
}

void apply_aspect_ratio() {
	// Allow us to use a consistent set of screen co-ordinates, even if the screen size changes
	if (use_correct_aspect_ratio) {
		SDL_SetRenderLogicalPresentation(renderer_, get_render_width() * 5, get_render_height() * 6, SDL_LOGICAL_PRESENTATION_LETTERBOX); // 4:3
	} else {
		SDL_SetRenderLogicalPresentation(renderer_, get_render_width(), get_render_height(), SDL_LOGICAL_PRESENTATION_LETTERBOX); // 16:10
	}
	window_resized();
}

void window_resized() {
	if (use_integer_scaling) {
		int window_width, window_height;
		SDL_GetRenderOutputSize(renderer_, &window_width, &window_height);
		int render_width, render_height;
		SDL_GetRenderLogicalPresentation(renderer_, &render_width, &render_height, NULL);
		// Disable integer scaling if it would result in downscaling.
		bool makes_sense = (window_width >= render_width && window_height >= render_height);
		SDL_RendererLogicalPresentation mode = makes_sense ? SDL_LOGICAL_PRESENTATION_INTEGER_SCALE : SDL_LOGICAL_PRESENTATION_LETTERBOX;
		SDL_SetRenderLogicalPresentation(renderer_, render_width, render_height, mode);
	}
}

void init_overlay(void) {
	if (overlay_surface == NULL) {
		overlay_surface = SDL_CreateSurface(get_render_width(), get_render_height(), SURFACE_FORMAT_32BPP);
		merged_surface = SDL_CreateSurface(get_render_width(), get_render_height(), SURFACE_FORMAT_24BPP);
	}
}

// "auto": Scale3x suits the high-resolution Mac art, but makes the low-resolution DOS and SNES art look worse.
static int get_scaling_type(void) {
	if (scaling_type == SCALING_AUTO) return uses_mac_graphics() ? SCALING_SCALE3X : SCALING_SHARP;
	return scaling_type;
}

// The edge smoothing's factor: 2 for Scale2x, 3 for Scale3x, 0 for the other scaling types.
static int get_smooth_factor(void) {
	int type = get_scaling_type();
	return type == SCALING_SCALE2X ? 2 : type == SCALING_SCALE3X ? 3 : 0;
}

static SDL_Surface* smooth_surface;
static SDL_Texture* texture_smooth;
static int smooth_factor; // the factor smooth_surface and texture_smooth were made for

static Uint32 rgb24_at(const SDL_Surface* surface, int x, int y) {
	Uint32 value = 0;
	memcpy(&value, (const byte*)surface->pixels + y * surface->pitch + x * 3, 3);
	return value;
}

// The smooth filter leaves text alone: the fonts and the title and story texts.
// A surface with text on it has a mask holding the colour of each text pixel (with the top byte set), 0 elsewhere.
#define TEXT_MASK_PROPERTY "sdlpop.text_mask"
#define TEXT_MASK_SET 0xFF000000u

// Test aid: "validate <replay> dump-frames=DIR dump-smooth" also saves the smoothed screens.
static bool is_smooth_dump_requested(void) {
	static int requested = -1;
	if (requested < 0) requested = is_validate_mode && check_param("dump-smooth") != NULL;
	return requested;
}

static bool is_text_mask_enabled(void) {
	return (get_smooth_factor() != 0 && renderer_ != NULL) || is_smooth_dump_requested();
}

static void free_text_mask(void* userdata, void* value) {
	SDL_free(value);
}

static Uint32* get_text_mask(SDL_Surface* surface, bool create) {
	if (surface == NULL) return NULL;
	SDL_PropertiesID props = SDL_GetSurfaceProperties(surface);
	Uint32* mask = SDL_GetPointerProperty(props, TEXT_MASK_PROPERTY, NULL);
	if (mask == NULL && create) {
		mask = SDL_calloc((size_t)surface->w * surface->h, sizeof(Uint32));
		// On failure SDL calls the cleanup, which frees the mask.
		if (mask != NULL && !SDL_SetPointerPropertyWithCleanup(props, TEXT_MASK_PROPERTY, mask, free_text_mask, NULL)) {
			return NULL;
		}
	}
	return mask;
}

static bool clip_to_surface(const SDL_Surface* surface, const SDL_Rect* rect, SDL_Rect* clipped) {
	SDL_Rect bounds = {0, 0, surface->w, surface->h};
	if (rect == NULL) {
		*clipped = bounds;
		return true;
	}
	return SDL_GetRectIntersection(rect, &bounds, clipped);
}

static void clear_text_mask(SDL_Surface* surface, const SDL_Rect* rect) {
	if (!is_text_mask_enabled()) return;
	Uint32* mask = get_text_mask(surface, false);
	SDL_Rect area;
	if (mask == NULL || !clip_to_surface(surface, rect, &area)) return;
	for (int y = area.y; y < area.y + area.h; ++y) {
		memset(mask + y * surface->w + area.x, 0, area.w * sizeof(Uint32));
	}
}

// Moves the mask along with a copy between surfaces. A keyed copy skips the source's transparent pixels.
static void copy_text_mask(SDL_Surface* source, const SDL_Rect* source_rect, SDL_Surface* target, const SDL_Rect* target_rect, bool keyed) {
	if (!is_text_mask_enabled()) return;
	Uint32* from = get_text_mask(source, false);
	Uint32* to = get_text_mask(target, from != NULL);
	if (to == NULL) return;
	SDL_Rect src, dst;
	if (!clip_to_surface(source, source_rect, &src) || !clip_to_surface(target, target_rect, &dst)) return;
	// The rectangles are inside the surfaces in practice; clipping only guards against bad ones.
	int w = MIN(src.w, dst.w);
	int h = MIN(src.h, dst.h);
	for (int y = 0; y < h; ++y) {
		Uint32* to_row = to + (dst.y + y) * target->w + dst.x;
		if (from == NULL) {
			if (!keyed) memset(to_row, 0, w * sizeof(Uint32));
			continue;
		}
		const Uint32* from_row = from + (src.y + y) * source->w + src.x;
		for (int x = 0; x < w; ++x) {
			if (!keyed || from_row[x] != 0) to_row[x] = from_row[x];
		}
	}
}

// The DOS colour number of each pixel of offscreen_surface and of the peels: what the DOS game has in its video memory.
#define COLOR_NUMBERS_PROPERTY "sdlpop.color_numbers"
#define PALETTE_ROW_PROPERTY "sdlpop.palette_row"

static void free_color_numbers(void* userdata, void* value) {
	SDL_free(value);
}

static byte* get_color_numbers(SDL_Surface* surface) {
	if (surface == NULL) return NULL;
	return SDL_GetPointerProperty(SDL_GetSurfaceProperties(surface), COLOR_NUMBERS_PROPERTY, NULL);
}

static void add_color_numbers(SDL_Surface* surface) {
	if (surface == NULL || uses_mac_graphics() || uses_snes_graphics()) return;
	byte* numbers = SDL_calloc(surface->w, surface->h);
	if (numbers != NULL) {
		SDL_SetPointerPropertyWithCleanup(SDL_GetSurfaceProperties(surface), COLOR_NUMBERS_PROPERTY, numbers, free_color_numbers, NULL);
	}
}

// The VGA palette row the image's 4-bit pixels use.
void set_image_palette_row(image_type* image, int row) {
	SDL_SetNumberProperty(SDL_GetSurfaceProperties(image), PALETTE_ROW_PROPERTY, row);
}

int get_image_palette_row(image_type* image) {
	return (int)SDL_GetNumberProperty(SDL_GetSurfaceProperties(image), PALETTE_ROW_PROPERTY, 0);
}

static byte image_pixel_to_color_number(int pixel, int palette_row) {
	if (graphics_mode != gmMcgaVga) return pixel & 15; // 16 + the colour, see convert_image_to_ega()
	return pixel == 0 ? 0 : pixel + palette_row * 16;
}

static bool get_visible_rect(SDL_Surface* target, const SDL_Rect* rect, SDL_Rect* visible) {
	SDL_Rect clip;
	SDL_GetSurfaceClipRect(target, &clip);
	return SDL_GetRectIntersection(rect, &clip, visible);
}

static void fill_color_numbers(SDL_Surface* target, const SDL_Rect* rect, byte color) {
	byte* numbers = get_color_numbers(target);
	SDL_Rect visible;
	if (numbers == NULL || !get_visible_rect(target, rect, &visible)) return;
	for (int y = visible.y; y < visible.y + visible.h; ++y) {
		memset(numbers + y * target->w + visible.x, color, visible.w);
	}
}

// Moves the colour numbers along with an image drawn at (left, top). A color other than -1 is drawn instead of the image's.
static void draw_color_numbers(SDL_Surface* target, SDL_Surface* image, const SDL_Rect* source_rect, int left, int top, bool transparent, int color) {
	byte* numbers = get_color_numbers(target);
	SDL_Rect dest_rect = {left, top, source_rect->w, source_rect->h};
	SDL_Rect visible;
	if (numbers == NULL || !get_visible_rect(target, &dest_rect, &visible)) return;
	const byte* source_numbers = get_color_numbers(image);
	int palette_row = get_image_palette_row(image);
	for (int y = visible.y; y < visible.y + visible.h; ++y) {
		int source_y = source_rect->y + y - top;
		if (source_y < 0 || source_y >= image->h) continue;
		const byte* source_row = (const byte*)image->pixels + source_y * image->pitch;
		byte* target_row = numbers + y * target->w;
		for (int x = visible.x; x < visible.x + visible.w; ++x) {
			int source_x = source_rect->x + x - left;
			if (source_x < 0 || source_x >= image->w) continue;
			byte number = 0; // truecolour images have no DOS colours
			bool visible_pixel;
			if (source_numbers != NULL) {
				number = source_numbers[source_y * image->w + source_x];
				visible_pixel = number != 0;
			} else if (image->format == SDL_PIXELFORMAT_INDEX8) {
				number = image_pixel_to_color_number(source_row[source_x], palette_row);
				visible_pixel = source_row[source_x] != 0;
			} else {
				Uint8 r, g, b, a = 0;
				SDL_ReadSurfacePixel(image, source_x, source_y, &r, &g, &b, &a);
				visible_pixel = a != 0;
			}
			if (transparent && !visible_pixel) continue;
			target_row[x] = color >= 0 ? color : number;
		}
	}
}

// Copies a rectangle as 24-bit pixels, the format the filter reads.
static SDL_Surface* copy_rect_rgb24(SDL_Surface* surface, const SDL_Rect* rect) {
	SDL_Surface* copy = SDL_CreateSurface(rect->w, rect->h, SURFACE_FORMAT_24BPP);
	if (copy == NULL) return NULL;
	SDL_BlendMode saved_blend;
	SDL_GetSurfaceBlendMode(surface, &saved_blend);
	SDL_SetSurfaceBlendMode(surface, SDL_BLENDMODE_NONE);
	SDL_Rect source_rect = *rect;
	SDL_BlitSurface(surface, &source_rect, copy, NULL);
	SDL_SetSurfaceBlendMode(surface, saved_blend);
	return copy;
}

static SDL_Surface* text_draw_target;
static SDL_Surface* text_draw_before;
static SDL_Rect text_draw_rect;

// Call around a drawing on current_target_surface (rect in render pixels, NULL = all of it).
void begin_text_draw(const SDL_Rect* rect) {
	text_draw_target = NULL;
	if (!is_text_mask_enabled() || current_target_surface == NULL) return;
	if (!clip_to_surface(current_target_surface, rect, &text_draw_rect)) return;
	text_draw_before = copy_rect_rgb24(current_target_surface, &text_draw_rect);
	if (text_draw_before != NULL) text_draw_target = current_target_surface;
}

// The pixels the drawing changed become text pixels, or stop being text pixels if it was not text.
void end_text_draw(bool is_text) {
	SDL_Surface* target = text_draw_target;
	SDL_Surface* before = text_draw_before;
	text_draw_target = NULL;
	text_draw_before = NULL;
	if (target == NULL) return;
	SDL_Surface* after = copy_rect_rgb24(target, &text_draw_rect);
	Uint32* mask = get_text_mask(target, is_text);
	if (after != NULL && mask != NULL) {
		for (int y = 0; y < text_draw_rect.h; ++y) {
			Uint32* mask_row = mask + (text_draw_rect.y + y) * target->w + text_draw_rect.x;
			for (int x = 0; x < text_draw_rect.w; ++x) {
				Uint32 pixel = rgb24_at(after, x, y);
				if (pixel != rgb24_at(before, x, y)) {
					mask_row[x] = is_text ? pixel | TEXT_MASK_SET : 0;
				}
			}
		}
	}
	SDL_DestroySurface(after);
	SDL_DestroySurface(before);
}

// The pixel still shows the text colour, or that colour darkened evenly by a fade.
static bool shows_text_colour(Uint32 mask, Uint32 pixel) {
	if (mask == 0) return false;
	mask &= ~TEXT_MASK_SET;
	if (pixel == mask) return true;
	int drop = -1;
	for (int shift = 0; shift < 24; shift += 8) {
		int text = (mask >> shift) & 0xFF;
		int shown = (pixel >> shift) & 0xFF;
		if (shown > 0) drop = text - shown;
	}
	if (drop <= 0) return false;
	for (int shift = 0; shift < 24; shift += 8) {
		int text = (mask >> shift) & 0xFF;
		int shown = (pixel >> shift) & 0xFF;
		if (shown != MAX(0, text - drop)) return false;
	}
	return true;
}

// Marks the pixels of the final picture that are text; false if there are none.
static bool find_text_pixels(SDL_Surface* surface, byte* is_text) {
	Uint32* screen_mask = get_text_mask(onscreen_surface_, false);
	Uint32* overlay_mask = surface == merged_surface ? get_text_mask(overlay_surface, false) : NULL;
	if (screen_mask == NULL && overlay_mask == NULL) return false;
	if (onscreen_surface_->w != surface->w || onscreen_surface_->h != surface->h) return false;
	bool found = false;
	for (int y = 0; y < surface->h; ++y) {
		for (int x = 0; x < surface->w; ++x) {
			int index = y * surface->w + x;
			Uint32 pixel = rgb24_at(surface, x, y);
			is_text[index] = (screen_mask != NULL && shows_text_colour(screen_mask[index], pixel)) ||
			                 (overlay_mask != NULL && shows_text_colour(overlay_mask[index], pixel));
			found |= is_text[index];
		}
	}
	return found;
}

// Scale2x / Scale3x edge smoothing (https://www.scale2x.it/algorithm) of a 24-bit surface into one 2 / 3 times larger.
// Text pixels become plain blocks, and their neighbours do not take their colour.
static bool scale_edges_surface(SDL_Surface* source, SDL_Surface* destination, int factor) {
	static byte* is_text;
	static int is_text_size;
	int size = source->w * source->h;
	if (is_text_size < size) {
		free(is_text);
		is_text = malloc(size);
		is_text_size = is_text != NULL ? size : 0;
	}
	if (!SDL_LockSurface(source)) return false;
	if (!SDL_LockSurface(destination)) {
		SDL_UnlockSurface(source);
		return false;
	}
	bool has_text = is_text != NULL && find_text_pixels(source, is_text);
	for (int y = 0; y < source->h; ++y) {
		int above = y > 0 ? y - 1 : y;
		int below = y + 1 < source->h ? y + 1 : y;
		for (int x = 0; x < source->w; ++x) {
			int left = x > 0 ? x - 1 : x;
			int right = x + 1 < source->w ? x + 1 : x;
			Uint32 a = rgb24_at(source, left, above), b = rgb24_at(source, x, above), c = rgb24_at(source, right, above);
			Uint32 d = rgb24_at(source, left, y), e = rgb24_at(source, x, y), f = rgb24_at(source, right, y);
			Uint32 g = rgb24_at(source, left, below), h = rgb24_at(source, x, below), i = rgb24_at(source, right, below);
			Uint32 out[9] = {e, e, e, e, e, e, e, e, e};
			if (has_text) {
				const byte* row_above = is_text + above * source->w;
				const byte* row = is_text + y * source->w;
				const byte* row_below = is_text + below * source->w;
				if (row[x]) b = h = d = f = e; // skips the smoothing below
				if (row_above[left]) a = e;
				if (row_above[x]) b = e;
				if (row_above[right]) c = e;
				if (row[left]) d = e;
				if (row[right]) f = e;
				if (row_below[left]) g = e;
				if (row_below[x]) h = e;
				if (row_below[right]) i = e;
			}
			if (b != h && d != f) {
				if (factor == 2) {
					out[0] = d == b ? d : e;
					out[1] = b == f ? f : e;
					out[2] = d == h ? d : e;
					out[3] = h == f ? f : e;
				} else {
					out[0] = d == b ? d : e;
					out[1] = ((d == b && e != c) || (b == f && e != a)) ? b : e;
					out[2] = b == f ? f : e;
					out[3] = ((d == b && e != g) || (d == h && e != a)) ? d : e;
					out[5] = ((b == f && e != i) || (h == f && e != c)) ? f : e;
					out[6] = d == h ? d : e;
					out[7] = ((d == h && e != i) || (h == f && e != g)) ? h : e;
					out[8] = h == f ? f : e;
				}
			}
			for (int row = 0; row < factor; ++row) {
				byte* dst = (byte*)destination->pixels + (y * factor + row) * destination->pitch + x * factor * 3;
				for (int col = 0; col < factor; ++col) {
					memcpy(dst + col * 3, &out[row * factor + col], 3);
				}
			}
		}
	}
	SDL_UnlockSurface(destination);
	SDL_UnlockSurface(source);
	return true;
}

void save_smoothed_screen(const char* path) {
	if (!is_smooth_dump_requested()) return;
	int factor = get_smooth_factor() != 0 ? get_smooth_factor() : 3;
	SDL_Surface* smoothed = SDL_CreateSurface(onscreen_surface_->w * factor, onscreen_surface_->h * factor, SURFACE_FORMAT_24BPP);
	if (smoothed != NULL && scale_edges_surface(onscreen_surface_, smoothed, factor) && !SDL_SaveBMP(smoothed, path)) {
		sdlperror("save_smoothed_screen: SDL_SaveBMP");
	}
	SDL_DestroySurface(smoothed);
}

static void destroy_texture(SDL_Texture** texture);

void init_scaling(void) {
	// Don't crash in validate mode.
	if (renderer_ == NULL) return;

	int width = get_render_width();
	int height = get_render_height();
	if (texture_sharp == NULL) {
		texture_sharp = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, width, height);
		// SDL3 defaults to LINEAR, which would make sharp mode blurry.
		SDL_SetTextureScaleMode(texture_sharp, SDL_SCALEMODE_NEAREST);
	}
	int factor = get_smooth_factor();
	if (factor != 0 && factor != smooth_factor) { // switched between Scale2x and Scale3x
		SDL_DestroySurface(smooth_surface);
		smooth_surface = NULL;
		destroy_texture(&texture_smooth);
		smooth_factor = factor;
	}
	if (get_scaling_type() == SCALING_FUZZY) {
		if (texture_fuzzy == NULL) {
			texture_fuzzy = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_TARGET, width * 2, height * 2);
			SDL_SetTextureScaleMode(texture_fuzzy, SDL_SCALEMODE_LINEAR);
		}
		target_texture = texture_fuzzy;
	} else if (get_scaling_type() == SCALING_BLURRY) {
		if (texture_blurry == NULL) {
			texture_blurry = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, width, height);
			SDL_SetTextureScaleMode(texture_blurry, SDL_SCALEMODE_LINEAR);
		}
		target_texture = texture_blurry;
	} else if (factor != 0) {
		if (smooth_surface == NULL) {
			smooth_surface = SDL_CreateSurface(width * factor, height * factor, SURFACE_FORMAT_24BPP);
		}
		if (texture_smooth == NULL) {
			texture_smooth = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, width * factor, height * factor);
			SDL_SetTextureScaleMode(texture_smooth, SDL_SCALEMODE_LINEAR);
		}
		target_texture = smooth_surface != NULL ? texture_smooth : NULL;
	} else {
		target_texture = texture_sharp;
	}
	if (target_texture == NULL) {
		sdlperror("init_scaling: SDL_CreateTexture");
		quit(1);
	}
}

static void destroy_texture(SDL_Texture** texture) {
	if (*texture != NULL) SDL_DestroyTexture(*texture);
	*texture = NULL;
}

// After the graphics were switched (and so the render scale): makes again what set_gr_mode() sized by it.
void recreate_render_surfaces(void) {
	bool target_was_onscreen = current_target_surface == onscreen_surface_;
	SDL_DestroySurface(onscreen_surface_);
	onscreen_surface_ = SDL_CreateSurface(get_render_width(), get_render_height(), SURFACE_FORMAT_24BPP);
	if (onscreen_surface_ == NULL) {
		sdlperror("recreate_render_surfaces: SDL_CreateSurface");
		quit(1);
	}
	if (target_was_onscreen) current_target_surface = onscreen_surface_;
	SDL_DestroySurface(overlay_surface);
	SDL_DestroySurface(merged_surface);
	overlay_surface = merged_surface = NULL;
	init_overlay();
	SDL_DestroySurface(smooth_surface);
	smooth_surface = NULL;
	destroy_texture(&texture_sharp);
	destroy_texture(&texture_fuzzy);
	destroy_texture(&texture_blurry);
	destroy_texture(&texture_smooth);
	target_texture = NULL;
	if (renderer_ != NULL) apply_aspect_ratio();
	init_scaling();
}

// seg009:38ED
void set_gr_mode(byte grmode) {
#ifdef SDL_HINT_WINDOWS_DISABLE_THREAD_NAMING
	SDL_SetHint(SDL_HINT_WINDOWS_DISABLE_THREAD_NAMING, "1");
#endif
	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
		sdlperror("set_gr_mode: SDL_Init");
		quit(1);
	}
	// Without an audio device the game still runs, silently.
	if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
		printf("Warning: Audio subsystem unavailable: %s\n", SDL_GetError());
	}

	if (enable_controller_rumble) {
		if (!SDL_InitSubSystem(SDL_INIT_HAPTIC)) {
			printf("Warning: Haptic subsystem unavailable, ignoring enable_controller_rumble = true\n");
		}
	}

	//SDL_EnableUNICODE(1); //deprecated
	Uint32 flags = 0;
	if (!start_fullscreen) start_fullscreen = check_param("full") != NULL;
	if (start_fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
	flags |= SDL_WINDOW_RESIZABLE;
	flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY; // for Retina displays

	// Should use different default window dimensions when using 4:3 aspect ratio
	if (use_correct_aspect_ratio && pop_window_width == 640 && pop_window_height == 400) {
		pop_window_height = 480;
	}

#if _WIN32
	// Tell Windows that the application is DPI aware, to prevent unwanted bitmap stretching.
	// SetProcessDPIAware() is only available on Windows Vista and later, so we need to load it dynamically.
	typedef BOOL (WINAPI * dpiaware)(void);
	HMODULE user32dll = LoadLibraryA("User32.dll");
	if (user32dll) {
		dpiaware SetProcessDPIAware = (dpiaware)GetProcAddress(user32dll, "SetProcessDPIAware");
		if (SetProcessDPIAware) {
			SetProcessDPIAware();
		}
		FreeLibrary(user32dll);
	}
#endif

#ifdef USE_REPLAY
	if (!is_validate_mode) // run without a window if validating a replay
#endif
		window_ = SDL_CreateWindow(WINDOW_TITLE, pop_window_width, pop_window_height, flags);
	// Make absolutely sure that VSync will be off, to prevent timer issues.
	SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0");
	{
		const char* renderer_name = (use_hardware_acceleration == 0) ? "software" : NULL;
		renderer_ = SDL_CreateRenderer(window_, renderer_name);
	}

	SDL_Surface* icon = load_png_file_as_surface(locate_file("data/icon.png"));
	if (icon == NULL) {
		sdlperror("set_gr_mode: Could not load icon");
	} else {
		SDL_SetWindowIcon(window_, icon);
	}

	apply_aspect_ratio();
	window_resized();

	/* Everything is blitted to onscreen_surface_ (a software surface); every screen
	 * update copies it into target_texture, which the SDL renderer then displays.
	 * The function handling screen updates is update_screen().
	 * */
	onscreen_surface_ = SDL_CreateSurface(get_render_width(), get_render_height(), SURFACE_FORMAT_24BPP);
	if (onscreen_surface_ == NULL) {
		sdlperror("set_gr_mode: SDL_CreateRGBSurface");
		quit(1);
	}
	init_overlay();
	init_scaling();
	if (start_fullscreen) {
		SDL_HideCursor();
	}


	//SDL_WM_SetCaption(WINDOW_TITLE, NULL);
//	if (!SDL_EnableKeyRepeat(SDL_DEFAULT_REPEAT_DELAY, SDL_DEFAULT_REPEAT_INTERVAL)) {  //deprecated
//		sdlperror("set_gr_mode: SDL_EnableKeyRepeat");
//		quit(1);
//	}
	graphics_mode = gmMcgaVga;
#ifdef USE_TEXT
	load_font();
#endif
}

SDL_Surface* get_final_surface() {
	if (!is_overlay_displayed) {
		return onscreen_surface_;
	} else {
		return merged_surface;
	}
}

void draw_overlay(void) {
	int overlay = 0;
	is_overlay_displayed = false;
#ifdef USE_DEBUG_CHEATS
	if (is_timer_displayed && start_level > 0) overlay = 1; // Timer overlay
	else if (fixes->fix_quicksave_during_feather &&
	         is_feather_timer_displayed &&
	         start_level > 0 &&
	         is_feather_fall > 0) {
		overlay = 3; // Feather timer overlay
	}
#endif
#ifdef USE_MENU
	// Menu overlay - not drawn here directly, only copied from the overlay surface.
	if (is_paused && is_menu_shown) overlay = 2;
#endif
	if (overlay != 0) {
		is_overlay_displayed = true;
		surface_type* saved_target_surface = current_target_surface;
		current_target_surface = overlay_surface;
		rect_type drawn_rect;
		if (overlay == 1) {
#ifdef USE_DEBUG_CHEATS
			char timer_text[32];
			if (rem_min < 0) {
				snprintf(timer_text, sizeof(timer_text), "%02d:%02d:%02d",
				         -(rem_min + 1), (719 - rem_tick) / 12, (719 - rem_tick) % 12);
			} else {
				snprintf(timer_text, sizeof(timer_text), "%02d:%02d:%02d",
				         rem_min - 1, rem_tick / 12, rem_tick % 12);
			}
			int expected_numeric_chars = 6;
			int extra_numeric_chars = MAX(0, (int)strnlen(timer_text, sizeof(timer_text)) - 8);
			int line_width = 5 + (expected_numeric_chars + extra_numeric_chars) * 9;

			rect_type timer_box_rect = {0, 0, 11, 2 + line_width};
			rect_type timer_text_rect = {2, 2, 10, 100};
			draw_rect_with_alpha(&timer_box_rect, color_0_black, 128);
			show_text(&timer_text_rect, halign_left, valign_top, timer_text);

#ifdef USE_REPLAY
			// During playback, display the number of ticks since start, if the timer is shown (debug cheats: T).
			if (replaying) {
				char ticks_text[12];
				snprintf(ticks_text, sizeof(ticks_text), "T: %d", curr_tick);
				rect_type ticks_box_rect = timer_box_rect;
				ticks_box_rect.top += 12;
				ticks_box_rect.bottom += 12;
				rect_type ticks_text_rect = timer_text_rect;
				ticks_text_rect.top += 12;
				ticks_text_rect.bottom += 12;

				draw_rect_with_alpha(&ticks_box_rect, color_0_black, 128);
				show_text(&ticks_text_rect, halign_left, valign_top, ticks_text);

				timer_box_rect.bottom += 12;
			}
#endif

			drawn_rect = timer_box_rect; // Only need to blit this bit to the merged_surface.
#endif
		} else if (overlay == 3) { // Feather timer
#ifdef USE_DEBUG_CHEATS
			char timer_text[32];
			int ticks_per_sec = get_ticks_per_sec(timer_1);
			snprintf(timer_text, sizeof(timer_text), "%02d:%02d", is_feather_fall / ticks_per_sec, is_feather_fall % ticks_per_sec);
			int expected_numeric_chars = 6;
			int extra_numeric_chars = MAX(0, (int)strnlen(timer_text, sizeof(timer_text)) - 8);
			int line_width = 5 + (expected_numeric_chars + extra_numeric_chars) * 9;

			rect_type timer_box_rect = {0, 0, 11, 2 + line_width};
			rect_type timer_text_rect = {2, 2, 10, 100};
			draw_rect_with_alpha(&timer_box_rect, color_0_black, 128);
			show_text_with_color(&timer_text_rect, halign_left, valign_top, timer_text, color_10_brightgreen);

			drawn_rect = timer_box_rect; // Only need to blit this bit to the merged_surface.
#endif
		} else {
			drawn_rect = screen_rect; // We'll blit the whole contents of overlay_surface to the merged_surface.
		}
		SDL_Rect sdl_rect;
		rect_to_sdlrect(&drawn_rect, &sdl_rect);
		SDL_BlitSurface(onscreen_surface_, NULL, merged_surface, NULL);
		SDL_BlitSurface(overlay_surface, &sdl_rect, merged_surface, &sdl_rect);
		current_target_surface = saved_target_surface;
	}
}

// The 16 colours' patterns on CGA and Hercules: one byte per line & 3 with 4 pixels of 2 bits (PRINCE.EXE 1.0's table,
// file 0x1D07D).
static const byte color_patterns[16][4] = {
	{0x00, 0x00, 0x00, 0x00}, {0x66, 0x99, 0x66, 0x99}, {0xEE, 0xBB, 0xEE, 0xBB}, {0xDD, 0x77, 0xDD, 0x77},
	{0x33, 0xCC, 0x33, 0xCC}, {0x44, 0x11, 0x44, 0x11}, {0x88, 0x22, 0x88, 0x22}, {0x55, 0xAA, 0x55, 0xAA},
	{0x66, 0x66, 0x66, 0x66}, {0x55, 0x55, 0x55, 0x55}, {0xAA, 0xFF, 0xAA, 0xFF}, {0xBB, 0xBB, 0xBB, 0xBB},
	{0xAA, 0xAA, 0xAA, 0xAA}, {0x55, 0xFF, 0x55, 0xFF}, {0x77, 0x77, 0x77, 0x77}, {0xFF, 0xFF, 0xFF, 0xFF},
};
// The monitor's colour: amber (herc), green (herc2).
static const SDL_Color herc_monitor_colors[] = {{0xD2, 0x82, 0x00, 0xFF}, {0x41, 0xFF, 0x00, 0xFF}};
static SDL_Surface* herc_surface = NULL;
static SDL_Texture* herc_texture = NULL;
extern rgb_type palette[256];

int herc_monitor_count(void) {
	return COUNT(herc_monitor_colors);
}

static int nearest_hc_color(int r, int g, int b) {
	int best = 0, best_distance = INT_MAX;
	for (int i = 0; i < 16; ++i) {
		int dr = r - (palette[i].r << 2), dg = g - (palette[i].g << 2), db = b - (palette[i].b << 2);
		int distance = dr * dr + dg * dg + db * db;
		if (distance < best_distance) {
			best_distance = distance;
			best = i;
		}
	}
	return best;
}

// Draws width x height pixels of the source as Hercules dots at (left, top) of the RGB24 target, 2 dots per pixel. An
// image pixel's marker colour (0..3, see convert_image_to_ega()) shows its two bits; any other colour its pattern of the 16.
static void draw_herc_dots(SDL_Surface* source, int width, int height, SDL_Surface* target, int left, int top) {
	const SDL_PixelFormatDetails* format = SDL_GetPixelFormatDetails(source->format);
	SDL_Palette* source_palette = SDL_GetSurfacePalette(source);
	SDL_Color lit = herc_monitor_colors[herc_monitor];
	SDL_FillSurfaceRect(target, NULL, 0);
	if (!SDL_LockSurface(source) || !SDL_LockSurface(target)) {
		sdlperror("draw_herc_dots: SDL_LockSurface");
		quit(1);
	}
	int bytes = format->bytes_per_pixel;
	for (int y = 0; y < height; ++y) {
		const byte* row = (const byte*)source->pixels + y * source->pitch;
		byte* out = (byte*)target->pixels + (top + y) * target->pitch;
		for (int x = 0; x < width; ++x) {
			Uint32 pixel = 0;
			memcpy(&pixel, row + x * bytes, bytes);
			Uint8 r, g, b;
			SDL_GetRGB(pixel, format, source_palette, &r, &g, &b);
			int dot_x = left + 2 * x;
			int dots;
			if (r == g && g == b && r <= 3) {
				dots = r;
			} else {
				byte pattern = color_patterns[nearest_hc_color(r, g, b)][(top + y) & 3];
				dots = ((pattern >> (7 - (dot_x & 7))) & 1) << 1 | ((pattern >> (6 - (dot_x & 7))) & 1);
			}
			for (int dot = 0; dot < 2; ++dot) {
				if (dots & (2 >> dot)) {
					byte* p = out + (dot_x + dot) * 3;
					p[0] = lit.r;
					p[1] = lit.g;
					p[2] = lit.b;
				}
			}
		}
	}
	SDL_UnlockSurface(target);
	SDL_UnlockSurface(source);
}

// The Hercules screen: the 320x200 picture centred on the card's 720x348 dots.
SDL_Surface* make_herc_screen(SDL_Surface* surface) {
	if (herc_surface == NULL) {
		herc_surface = SDL_CreateSurface(HERC_WIDTH, HERC_HEIGHT, SDL_PIXELFORMAT_RGB24);
		if (herc_surface == NULL) {
			sdlperror("make_herc_screen: SDL_CreateSurface");
			quit(1);
		}
	}
	draw_herc_dots(surface, MIN(surface->w, 320), MIN(surface->h, 200), herc_surface, HERC_LEFT, HERC_TOP);
	return herc_surface;
}

// A new surface (the caller frees it) with the whole picture as Hercules dots, twice as wide.
SDL_Surface* make_herc_image(SDL_Surface* surface) {
	SDL_Surface* image = SDL_CreateSurface(2 * surface->w, surface->h, SDL_PIXELFORMAT_RGB24);
	if (image != NULL) {
		draw_herc_dots(surface, surface->w, surface->h, image, 0, 0);
	}
	return image;
}

// Vsync is only on for a flash and its removal, and for the update that repeats each of them:
// without it, the repeat could replace the picture in the middle of a refresh.
static int vsync_updates_left = 0;

static void present_screen(void) {
	SDL_RenderPresent(renderer_);
	if (vsync_updates_left > 0 && --vsync_updates_left == 0) {
		SDL_SetRenderVSync(renderer_, 0);
	}
}

void update_screen() {
	draw_overlay();
	SDL_Surface* surface = get_final_surface();
	if (graphics_mode == gmHgaHerc && renderer_ != NULL) {
		make_herc_screen(surface);
		if (herc_texture == NULL) {
			herc_texture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, HERC_WIDTH, HERC_HEIGHT);
			SDL_SetTextureScaleMode(herc_texture, SDL_SCALEMODE_NEAREST);
		}
		SDL_UpdateTexture(herc_texture, NULL, herc_surface->pixels, herc_surface->pitch);
		SDL_RenderClear(renderer_);
		// 4:3 shows the card's whole screen, as on its monitor; otherwise the picture fills the window.
		SDL_FRect picture = {HERC_LEFT, HERC_TOP, 640, 200};
		SDL_RenderTexture(renderer_, herc_texture, use_correct_aspect_ratio ? NULL : &picture, NULL);
		present_screen();
		return;
	}
	init_scaling();
	if (get_scaling_type() == SCALING_FUZZY) {
		// Make "fuzzy pixels" like DOSBox does:
		// First scale to double size with nearest-neighbor scaling, then scale to full screen with smooth scaling.
		// The result is not as blurry as if we did only a smooth scaling, but not as sharp as if we did only nearest-neighbor scaling.
		SDL_UpdateTexture(texture_sharp, NULL, surface->pixels, surface->pitch);
		SDL_SetRenderTarget(renderer_, target_texture);
		SDL_RenderClear(renderer_);
		SDL_RenderTexture(renderer_, texture_sharp, NULL, NULL);
		SDL_SetRenderTarget(renderer_, NULL);
	} else if (get_smooth_factor() != 0) {
		if (scale_edges_surface(surface, smooth_surface, get_smooth_factor())) {
			SDL_UpdateTexture(target_texture, NULL, smooth_surface->pixels, smooth_surface->pitch);
		}
	} else {
		SDL_UpdateTexture(target_texture, NULL, surface->pixels, surface->pitch);
	}
	SDL_RenderClear(renderer_);
	SDL_RenderTexture(renderer_, target_texture, NULL, NULL);
	present_screen();
}

// seg009:9289
void set_pal_arr(int start, int count, const rgb_type* array) {
	// stub
	for (int i = 0; i < count; ++i) {
		if (array) {
			set_pal(start + i, array[i].r, array[i].g, array[i].b);
		} else {
			set_pal(start + i, 0, 0, 0);
		}
	}
}

// Until the game sets a colour, it is the VGA BIOS's default one. The shadow shows some of those.
rgb_type palette[256] = {
	{0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, // set_hc_pal()
	{0, 0, 0}, {5, 5, 5}, {8, 8, 8}, {11, 11, 11}, {14, 14, 14}, {17, 17, 17}, {20, 20, 20}, {24, 24, 24},
	{28, 28, 28}, {32, 32, 32}, {36, 36, 36}, {40, 40, 40}, {45, 45, 45}, {50, 50, 50}, {56, 56, 56}, {63, 63, 63},
	{0, 0, 63}, {16, 0, 63}, {31, 0, 63}, {47, 0, 63}, {63, 0, 63}, {63, 0, 47}, {63, 0, 31}, {63, 0, 16},
	{63, 0, 0}, {63, 16, 0}, {63, 31, 0}, {63, 47, 0}, {63, 63, 0}, {47, 63, 0}, {31, 63, 0}, {16, 63, 0},
	{0, 63, 0}, {0, 63, 16}, {0, 63, 31}, {0, 63, 47}, {0, 63, 63}, {0, 47, 63}, {0, 31, 63}, {0, 16, 63},
	{31, 31, 63}, {39, 31, 63}, {47, 31, 63}, {55, 31, 63}, {63, 31, 63}, {63, 31, 55}, {63, 31, 47}, {63, 31, 39},
	{63, 31, 31}, {63, 39, 31}, {63, 47, 31}, {63, 55, 31}, {63, 63, 31}, {55, 63, 31}, {47, 63, 31}, {39, 63, 31},
	{31, 63, 31}, {31, 63, 39}, {31, 63, 47}, {31, 63, 55}, {31, 63, 63}, {31, 55, 63}, {31, 47, 63}, {31, 39, 63},
	{45, 45, 63}, {49, 45, 63}, {54, 45, 63}, {58, 45, 63}, {63, 45, 63}, {63, 45, 58}, {63, 45, 54}, {63, 45, 49},
	{63, 45, 45}, {63, 49, 45}, {63, 54, 45}, {63, 58, 45}, {63, 63, 45}, {58, 63, 45}, {54, 63, 45}, {49, 63, 45},
	{45, 63, 45}, {45, 63, 49}, {45, 63, 54}, {45, 63, 58}, {45, 63, 63}, {45, 58, 63}, {45, 54, 63}, {45, 49, 63},
	{0, 0, 28}, {7, 0, 28}, {14, 0, 28}, {21, 0, 28}, {28, 0, 28}, {28, 0, 21}, {28, 0, 14}, {28, 0, 7},
	{28, 0, 0}, {28, 7, 0}, {28, 14, 0}, {28, 21, 0}, {28, 28, 0}, {21, 28, 0}, {14, 28, 0}, {7, 28, 0},
	{0, 28, 0}, {0, 28, 7}, {0, 28, 14}, {0, 28, 21}, {0, 28, 28}, {0, 21, 28}, {0, 14, 28}, {0, 7, 28},
	{14, 14, 28}, {17, 14, 28}, {21, 14, 28}, {24, 14, 28}, {28, 14, 28}, {28, 14, 24}, {28, 14, 21}, {28, 14, 17},
	{28, 14, 14}, {28, 17, 14}, {28, 21, 14}, {28, 24, 14}, {28, 28, 14}, {24, 28, 14}, {21, 28, 14}, {17, 28, 14},
	{14, 28, 14}, {14, 28, 17}, {14, 28, 21}, {14, 28, 24}, {14, 28, 28}, {14, 24, 28}, {14, 21, 28}, {14, 17, 28},
	{20, 20, 28}, {22, 20, 28}, {24, 20, 28}, {26, 20, 28}, {28, 20, 28}, {28, 20, 26}, {28, 20, 24}, {28, 20, 22},
	{28, 20, 20}, {28, 22, 20}, {28, 24, 20}, {28, 26, 20}, {28, 28, 20}, {26, 28, 20}, {24, 28, 20}, {22, 28, 20},
	{20, 28, 20}, {20, 28, 22}, {20, 28, 24}, {20, 28, 26}, {20, 28, 28}, {20, 26, 28}, {20, 24, 28}, {20, 22, 28},
	{0, 0, 16}, {4, 0, 16}, {8, 0, 16}, {12, 0, 16}, {16, 0, 16}, {16, 0, 12}, {16, 0, 8}, {16, 0, 4},
	{16, 0, 0}, {16, 4, 0}, {16, 8, 0}, {16, 12, 0}, {16, 16, 0}, {12, 16, 0}, {8, 16, 0}, {4, 16, 0},
	{0, 16, 0}, {0, 16, 4}, {0, 16, 8}, {0, 16, 12}, {0, 16, 16}, {0, 12, 16}, {0, 8, 16}, {0, 4, 16},
	{8, 8, 16}, {10, 8, 16}, {12, 8, 16}, {14, 8, 16}, {16, 8, 16}, {16, 8, 14}, {16, 8, 12}, {16, 8, 10},
	{16, 8, 8}, {16, 10, 8}, {16, 12, 8}, {16, 14, 8}, {16, 16, 8}, {14, 16, 8}, {12, 16, 8}, {10, 16, 8},
	{8, 16, 8}, {8, 16, 10}, {8, 16, 12}, {8, 16, 14}, {8, 16, 16}, {8, 14, 16}, {8, 12, 16}, {8, 10, 16},
	{11, 11, 16}, {12, 11, 16}, {13, 11, 16}, {15, 11, 16}, {16, 11, 16}, {16, 11, 15}, {16, 11, 13}, {16, 11, 12},
	{16, 11, 11}, {16, 12, 11}, {16, 13, 11}, {16, 15, 11}, {16, 16, 11}, {15, 16, 11}, {13, 16, 11}, {12, 16, 11},
	{11, 16, 11}, {11, 16, 12}, {11, 16, 13}, {11, 16, 15}, {11, 16, 16}, {11, 15, 16}, {11, 13, 16}, {11, 12, 16},
	{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0},
};

// seg009:92DF
void set_pal(int index, int red, int green, int blue) {
	// stub
	//palette[index] = ((red&0x3F)<<2)|((green&0x3F)<<2<<8)|((blue&0x3F)<<2<<16);
	palette[index].r = red;
	palette[index].g = green;
	palette[index].b = blue;
}

// seg009:969C
int add_palette_bits(byte n_colors) {
	// stub
	return 0;
}

// seg009:9C36
int find_first_pal_row(int which_rows_mask) {
	word which_row = 0;
	word row_mask = 1;
	do {
		if (row_mask & which_rows_mask) {
			return which_row;
		}
		++which_row;
		row_mask <<= 1;
	} while (which_row < 16);
	return 0;
}

// seg009:9C6C
int get_text_color(int cga_color, int low_half, int high_half_mask) {
	if (graphics_mode == gmCga || graphics_mode == gmHgaHerc) {
		return cga_color;
	} else if (graphics_mode == gmMcgaVga && high_half_mask != 0) {
		return (find_first_pal_row(high_half_mask) << 4) + low_half;
	} else {
		return low_half;
	}
}

// Whether the loaded mod has its own copy of this resource, in its DAT or its data folder.
bool mod_provides_resource(const dat_type* dat, int resource_id, const char* extension) {
	if (!use_custom_levelset || skip_mod_data_files) return false;
	if (dat->from_mod && dat->dat_table != NULL) {
		const dat_table_type* dat_table = dat->dat_table;
		for (int i = 0; i < SDL_Swap16LE(dat_table->res_count); ++i) {
			if (SDL_Swap16LE(dat_table->entries[i].id) == resource_id) {
				// Empty images in DATs fall back to the folders, as in load_from_opendats_metadata().
				if (strcmp(extension, "png") != 0 || SDL_Swap16LE(dat_table->entries[i].size) > 2) return true;
				break;
			}
		}
	}
	char folder[POP_MAX_PATH];
	dat_folder_name(dat, folder, sizeof(folder));
	char path[POP_MAX_PATH];
	snprintf_check(path, sizeof(path), "%s/data/%s/res%d.%s", mod_data_path, folder, resource_id, extension);
	return file_exists(locate_file(path));
}

void load_from_opendats_metadata(int resource_id, const char* extension, FILE** out_fp, data_location* result, byte* checksum, int* size, dat_type** out_pointer) {
	char image_filename[POP_MAX_PATH];
	FILE* fp = NULL;
	*result = data_none;
	// Go through all open DAT files.
	for (dat_type* pointer = dat_chain_ptr; fp == NULL && pointer != NULL; pointer = pointer->next_dat) {
		*out_pointer = pointer;
		FILE* snes_fp = open_snes_resource(pointer, resource_id, extension);
		if (snes_fp != NULL) {
			struct stat buf;
			if (fstat(fileno(snes_fp), &buf) == 0) {
				fp = snes_fp;
				*result = data_directory;
				*size = (int)buf.st_size;
				continue;
			}
			fclose(snes_fp);
		}
		if (pointer->handle != NULL) {
			// If it's an actual DAT file:
			fp = pointer->handle;
			dat_table_type* dat_table = pointer->dat_table;
			int i;
			for (i = 0; i < SDL_Swap16LE(dat_table->res_count); ++i) {
				if (SDL_Swap16LE(dat_table->entries[i].id) == resource_id) {
					break;
				}
			}
			if (i < SDL_Swap16LE(dat_table->res_count)) {
				// found
				*result = data_DAT;
				*size = SDL_Swap16LE(dat_table->entries[i].size);
				if (strcmp(extension, "png") == 0 && *size <= 2) {
					// Skip empty images in DATs, so we can fall back to directories.
					// This is useful for teleport graphics for example.
					fp = NULL;
					*result = data_none;
					*size = 0;
				} else if (fseek(fp, SDL_Swap32LE(dat_table->entries[i].offset), SEEK_SET) ||
				           fread(checksum, 1, 1, fp) != 1
				          ) {
					printf("Cannot seek or cannot read checksum: ");
					perror(pointer->filename);
					fp = NULL;
				}
			} else {
				// not found
				fp = NULL;
			}
		}
		// If the image is not in the DAT then try the directory as well.
		if (*result == data_none) {
			// If it's a directory:
			char filename_no_ext[POP_MAX_PATH];
			// strip the .DAT file extension from the filename (use folders simply named TITLE, KID, VPALACE, etc.)
			strncpy(filename_no_ext, pointer->filename, sizeof(filename_no_ext));
			size_t len = strlen(filename_no_ext);
			if (len >= 5 && filename_no_ext[len - 4] == '.') {
				filename_no_ext[len - 4] = '\0'; // terminate, so ".DAT" is deleted from the filename
			}
			snprintf_check(image_filename, sizeof(image_filename), "data/%s/res%d.%s", filename_no_ext, resource_id, extension);
			if (!use_custom_levelset) {
				//printf("loading (binary) %s",image_filename);
				fp = fopen(locate_file(image_filename), "rb");
			} else {
				if (!skip_mod_data_files) {
					char image_filename_mod[POP_MAX_PATH];
					// before checking data/, first try mods/MODNAME/data/
					snprintf_check(image_filename_mod, sizeof(image_filename_mod), "%s/%s", mod_data_path, image_filename);
					//printf("loading (binary) %s",image_filename_mod);
					fp = fopen(locate_file(image_filename_mod), "rb");
				}
				if (fp == NULL && !skip_normal_data_files) {
					fp = fopen(locate_file(image_filename), "rb");
				}
			}

			if (fp != NULL) {
				struct stat buf;
				if (fstat(fileno(fp), &buf) == 0) {
					*result = data_directory;
					*size = (int)buf.st_size;
				} else {
					printf("Cannot fstat: ");
					perror(image_filename);
					fclose(fp);
					fp = NULL;
				}
			}
		}
	}
	*out_fp = fp;
	if (fp == NULL) {
		*result = data_none;
//		printf(" FAILED\n");
		//return NULL;
	}
	//...
}

// seg009:9F34
void close_dat(dat_type* pointer) {
	dat_type** prev = &dat_chain_ptr;
	dat_type* curr = dat_chain_ptr;
	while (curr != NULL) {
		if (curr == pointer) {
			*prev = curr->next_dat;
			if (curr->handle) fclose(curr->handle);
			if (curr->dat_table) free(curr->dat_table);
			free(curr);
			return;
		}
		curr = curr->next_dat;
		prev = &((*prev)->next_dat);
	}
	// stub
}

// seg009:9F80
void* load_from_opendats_alloc(int resource, const char* extension, data_location* out_result, int* out_size) {
	// stub
	//printf("id = %d\n",resource);
	dat_type* pointer;
	data_location result;
	byte checksum;
	int size;
	FILE* fp = NULL;
	load_from_opendats_metadata(resource, extension, &fp, &result, &checksum, &size, &pointer);
	if (out_result != NULL) *out_result = result;
	if (out_size != NULL) *out_size = size;
	if (result == data_none) return NULL;
	void* area = malloc(size);
	//read(fd, area, size);
	if (fread(area, size, 1, fp) != 1) {
		fprintf(stderr, "%s: %s, resource %d, size %d, failed: %s\n",
		        __func__, pointer->filename, resource,
		        size, strerror(errno));
		free(area);
		area = NULL;
	}
	if (result == data_directory) fclose(fp);
	/* XXX: check checksum */
	return area;
}

// seg009:A172
int load_from_opendats_to_area(int resource, void* area, int length, const char* extension) {
	// stub
	//return 0;
	dat_type* pointer;
	data_location result;
	byte checksum;
	int size;
	FILE* fp = NULL;
	load_from_opendats_metadata(resource, extension, &fp, &result, &checksum, &size, &pointer);
	if (result == data_none) return 0;
	if (fread(area, MIN(size, length), 1, fp) != 1) {
		fprintf(stderr, "%s: %s, resource %d, size %d, failed: %s\n",
		        __func__, pointer->filename, resource,
		        size, strerror(errno));
		memset(area, 0, MIN(size, length));
	}
	if (result == data_directory) fclose(fp);
	/* XXX: check checksum */
	return 0;
}

// SDL-specific implementations

void rect_to_sdlrect(const rect_type* rect, SDL_Rect* sdlrect) {
	int scale = get_render_scale();
	sdlrect->x = rect->left * scale;
	sdlrect->y = rect->top * scale;
	sdlrect->w = (rect->right - rect->left) * scale;
	sdlrect->h = (rect->bottom - rect->top) * scale;
}

void method_1_blit_rect(surface_type* target_surface, surface_type* source_surface, const rect_type* target_rect, const rect_type* source_rect, int blit) {
	SDL_Rect src_rect;
	rect_to_sdlrect(source_rect, &src_rect);
	SDL_Rect dest_rect;
	rect_to_sdlrect(target_rect, &dest_rect);

	if (blit == blitters_0_no_transp) {
		// Disable transparency.
		if (!SDL_SetSurfaceColorKey(source_surface, 0, 0)) {
			sdlperror("method_1_blit_rect: SDL_SetSurfaceColorKey");
			quit(1);
		}
	} else {
		// Enable transparency.
		if (!SDL_SetSurfaceColorKey(source_surface, true, 0)) {
			sdlperror("method_1_blit_rect: SDL_SetSurfaceColorKey");
			quit(1);
		}
	}
	copy_text_mask(source_surface, &src_rect, target_surface, &dest_rect, blit != blitters_0_no_transp);
	// A dialog copies the visible screen here: that is the same picture, so its numbers stay.
	if (get_color_numbers(source_surface) != NULL) {
		draw_color_numbers(target_surface, source_surface, &src_rect, dest_rect.x, dest_rect.y, blit != blitters_0_no_transp, -1);
	}
	if (!SDL_BlitSurface(source_surface, &src_rect, target_surface, &dest_rect)) {
		sdlperror("method_1_blit_rect: SDL_BlitSurface");
		quit(1);
	}
}

// CGA and Hercules draw a single colour as its pattern, through the image's 2-bit pixels as a mask.
static bool draw_mono_pattern(image_type* image, int xpos, int ypos, byte color) {
	byte* numbers = get_color_numbers(current_target_surface);
	if ((graphics_mode != gmCga && graphics_mode != gmHgaHerc) || numbers == NULL || image->format != SDL_PIXELFORMAT_INDEX8) {
		return false;
	}
	bool one_bit = SDL_GetBooleanProperty(SDL_GetSurfaceProperties(image), ONE_BIT_PROPERTY, false);
	SDL_Rect rect = {xpos, ypos, image->w, image->h};
	SDL_Rect visible;
	if (!get_visible_rect(current_target_surface, &rect, &visible)) return true;
	for (int y = visible.y; y < visible.y + visible.h; ++y) {
		const byte* source = (const byte*)image->pixels + (y - ypos) * image->pitch;
		for (int x = visible.x; x < visible.x + visible.w; ++x) {
			byte pixel = source[x - xpos];
			if (pixel == 0) continue;
			byte mask = one_bit || pixel < 16 ? 3 : pixel & 3; // 16 + the colour
			byte pattern = (color_patterns[color & 15][y & 3] >> (6 - 2 * (x & 3))) & 3;
			byte* number = numbers + y * current_target_surface->w + x;
			*number = (*number & ~mask & 3) | (pattern & mask);
			SDL_Color rgb = {*number, *number, *number, SDL_ALPHA_OPAQUE}; // Hercules: make_herc_screen()'s markers
			if (graphics_mode == gmCga) rgb = cga_palettes[cga_palette][*number];
			SDL_WriteSurfacePixel(current_target_surface, x, y, rgb.r, rgb.g, rgb.b, SDL_ALPHA_OPAQUE);
		}
	}
	return true;
}

image_type* method_3_blit_mono(image_type* image, int xpos, int ypos, int blitter, byte color) {
	if (draw_mono_pattern(image, xpos, ypos, color)) return image;
	int w = image->w;
	int h = image->h;
	// SDL3: SDL_ConvertSurface from INDEX8 can fail; build the ARGB surface manually.
	SDL_Surface* colored_image = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
	if (!colored_image) {
		sdlperror("method_3_blit_mono: SDL_CreateSurface");
		quit(1);
	}

	rgb_type palette_color = palette[color];
	uint32_t rgb_color = SDL_MapRGB(SDL_GetPixelFormatDetails(colored_image->format), NULL, palette_color.r << 2, palette_color.g << 2, palette_color.b << 2) & 0xFFFFFF;

	if (!SDL_LockSurface(image)) {
		SDL_DestroySurface(colored_image);
		sdlperror("method_3_blit_mono: SDL_LockSurface(src)");
		quit(1);
	}
	if (!SDL_LockSurface(colored_image)) {
		SDL_UnlockSurface(image);
		SDL_DestroySurface(colored_image);
		sdlperror("method_3_blit_mono: SDL_LockSurface(dst)");
		quit(1);
	}

	int src_stride = image->pitch;
	int dst_stride = colored_image->pitch;
	for (int y = 0; y < h; ++y) {
		byte* src_row = (byte*)image->pixels + src_stride * y;
		uint32_t* dst_row = (uint32_t*)((byte*)colored_image->pixels + dst_stride * y);
		for (int x = 0; x < w; ++x) {
			dst_row[x] = src_row[x] == 0 ? 0x00000000u : (0xFF000000u | rgb_color);
		}
	}

	SDL_UnlockSurface(colored_image);
	SDL_UnlockSurface(image);

	SDL_Rect src_rect = {0, 0, w, h};
	copy_native_image_properties(image, colored_image);
	SDL_SetSurfaceBlendMode(colored_image, SDL_BLENDMODE_BLEND);
	SDL_SetSurfaceBlendMode(current_target_surface, SDL_BLENDMODE_BLEND);
	SDL_SetSurfaceAlphaMod(colored_image, 255);
	if (get_render_scale() != 1) {
		blit_image_scaled_for_renderer(colored_image, &src_rect, current_target_surface, xpos, ypos);
	} else {
		SDL_Rect dest_rect = {xpos, ypos, w, h};
		draw_color_numbers(current_target_surface, image, &src_rect, xpos, ypos, true, color);
		if (!SDL_BlitSurface(colored_image, &src_rect, current_target_surface, &dest_rect)) {
			sdlperror("method_3_blit_mono: SDL_BlitSurface");
			quit(1);
		}
	}
	SDL_DestroySurface(colored_image);

	return image;
}

int safe_SDL_FillSurfaceRect(SDL_Surface* dst, const SDL_Rect* rect, Uint32 color) {
	return SDL_FillSurfaceRect(dst, rect, color);
}

const rect_type* method_5_rect(const rect_type* rect, int blit, byte color) {
	SDL_Rect dest_rect;
	rect_to_sdlrect(rect, &dest_rect);
	rgb_type palette_color = palette[color];
#ifndef USE_ALPHA
	uint32_t rgb_color = SDL_MapRGBA(SDL_GetPixelFormatDetails(current_target_surface->format), NULL, palette_color.r << 2, palette_color.g << 2, palette_color.b << 2, 0xFF);
#else
	uint32_t rgb_color = SDL_MapRGBA(SDL_GetPixelFormatDetails(current_target_surface->format), NULL, palette_color.r << 2, palette_color.g << 2, palette_color.b << 2, color == 0 ? SDL_ALPHA_TRANSPARENT : SDL_ALPHA_OPAQUE);
#endif
	clear_text_mask(current_target_surface, &dest_rect);
	fill_color_numbers(current_target_surface, &dest_rect, color);
	if (!safe_SDL_FillSurfaceRect(current_target_surface, &dest_rect, rgb_color)) {
		sdlperror("method_5_rect: SDL_FillSurfaceRect");
		quit(1);
	}
	return rect;
}

void draw_rect_with_alpha(const rect_type* rect, byte color, byte alpha) {
	SDL_Rect dest_rect;
	rect_to_sdlrect(rect, &dest_rect);
	rgb_type palette_color = palette[color];
	uint32_t rgb_color = SDL_MapRGBA(SDL_GetPixelFormatDetails(overlay_surface->format), NULL, palette_color.r << 2, palette_color.g << 2, palette_color.b << 2, alpha);
	clear_text_mask(current_target_surface, &dest_rect);
	if (!safe_SDL_FillSurfaceRect(current_target_surface, &dest_rect, rgb_color)) {
		sdlperror("draw_rect_with_alpha: SDL_FillSurfaceRect");
		quit(1);
	}
}

void draw_rect_contours(const rect_type* rect, byte color) {
	// TODO: handle 24 bit surfaces? (currently, 32 bit surface is assumed)
	if (SDL_GetPixelFormatDetails(current_target_surface->format)->bits_per_pixel != 32) {
		printf("draw_rect_contours: not implemented for %d bit surfaces\n", SDL_GetPixelFormatDetails(current_target_surface->format)->bits_per_pixel);
		return;
	}
	SDL_Rect dest_rect;
	rect_to_sdlrect(rect, &dest_rect);
	rgb_type palette_color = palette[color];
	uint32_t rgb_color = SDL_MapRGBA(SDL_GetPixelFormatDetails(overlay_surface->format), NULL, palette_color.r << 2, palette_color.g << 2, palette_color.b << 2, 0xFF);
	if (!SDL_LockSurface(current_target_surface)) {
		sdlperror("draw_rect_contours: SDL_LockSurface");
		quit(1);
	}
	int bytes_per_pixel = SDL_GetPixelFormatDetails(current_target_surface->format)->bytes_per_pixel;
	int pitch = current_target_surface->pitch;
	byte* pixels = current_target_surface->pixels;
	int xmin = MIN(dest_rect.x,               current_target_surface->w);
	int xmax = MIN(dest_rect.x + dest_rect.w, current_target_surface->w);
	int ymin = MIN(dest_rect.y,               current_target_surface->h);
	int ymax = MIN(dest_rect.y + dest_rect.h, current_target_surface->h);
	byte* row = pixels + ymin * pitch;
	uint32_t* pixel =  (uint32_t*) (row + xmin * bytes_per_pixel);
	for (int x = xmin; x < xmax; ++x) {
		*pixel++ = rgb_color;
	}
	for (int y = ymin + 1; y < ymax - 1; ++y) {
		row += pitch;
		*(uint32_t*)(row + xmin * bytes_per_pixel) = rgb_color;
		*(uint32_t*)(row + (xmax - 1)*bytes_per_pixel) = rgb_color;
	}
	pixel = (uint32_t*) (pixels + (ymax - 1) * pitch + xmin * bytes_per_pixel);
	for (int x = xmin; x < xmax; ++x) {
		*pixel++ = rgb_color;
	}

	SDL_UnlockSurface(current_target_surface);
}

void blit_xor(SDL_Surface* target_surface, SDL_Rect* dest_rect, SDL_Surface* image, SDL_Rect* src_rect) {
	SDL_Surface* helper_surface = SDL_CreateSurface(dest_rect->w, dest_rect->h, SURFACE_FORMAT_24BPP);
	if (helper_surface == NULL) {
		sdlperror("blit_xor: SDL_CreateRGBSurface");
		quit(1);
	}
	SDL_Surface* image_24 = SDL_ConvertSurface(image, helper_surface->format);
	//SDL_CreateSurface(src_rect->w, src_rect->h, SURFACE_FORMAT_24BPP);
	if (image_24 == NULL) {
		sdlperror("blit_xor: SDL_CreateRGBSurface");
		quit(1);
	}
	// At 2x the DOS image is smaller than the target area: scale it up first.
	SDL_Rect scaled_rect = {0, 0, dest_rect->w, dest_rect->h};
	if (dest_rect->w != src_rect->w || dest_rect->h != src_rect->h) {
		SDL_Surface* scaled = SDL_CreateSurface(dest_rect->w, dest_rect->h, SURFACE_FORMAT_24BPP);
		SDL_SetSurfaceColorKey(image_24, false, 0);
		SDL_SetSurfaceBlendMode(image_24, SDL_BLENDMODE_NONE);
		if (scaled == NULL || !SDL_BlitSurfaceScaled(image_24, src_rect, scaled, NULL, SDL_SCALEMODE_NEAREST)) {
			sdlperror("blit_xor: scale");
			quit(1);
		}
		SDL_DestroySurface(image_24);
		image_24 = scaled;
		src_rect = &scaled_rect;
	}
	SDL_Rect dest_rect2 = *src_rect;
	// Read what is currently where we want to draw the new image.
	if (!SDL_BlitSurface(target_surface, dest_rect, helper_surface, &dest_rect2)) {
		sdlperror("blit_xor: SDL_BlitSurface");
		quit(1);
	}
	if (!SDL_LockSurface(image_24)) {
		sdlperror("blit_xor: SDL_LockSurface");
		quit(1);
	}
	if (!SDL_LockSurface(helper_surface)) {
		sdlperror("blit_xor: SDL_LockSurface");
		quit(1);
	}
	int size = helper_surface->h * helper_surface->pitch;
	byte* p_src = (byte*) image_24->pixels;
	byte* p_dest = (byte*) helper_surface->pixels;

	// Xor the old area with the image.
	for (int i = 0; i < size; ++i) {
		*p_dest ^= *p_src;
		++p_src;
		++p_dest;
	}
	SDL_UnlockSurface(image_24);
	SDL_UnlockSurface(helper_surface);
	// Put the new area in place of the old one.
	if (!SDL_BlitSurface(helper_surface, src_rect, target_surface, dest_rect)) {
		sdlperror("blit_xor: SDL_BlitSurface 2065");
		quit(1);
	}
	SDL_DestroySurface(image_24);
	SDL_DestroySurface(helper_surface);
}

// Whether the image's pixels are DOS colour numbers: 1..15 in VGA, 16 + the colour in the other modes
// (see convert_image_to_ega()); 0 is transparent.
bool is_dos_index_image(const image_type* image) {
	if (image == NULL || image->format != SDL_PIXELFORMAT_INDEX8 || uses_mac_graphics() || uses_snes_graphics()) {
		return false;
	}
	int first_pixel = graphics_mode == gmMcgaVga ? 1 : 16;
	int last_pixel = graphics_mode == gmMcgaVga ? 15 : 31;
	for (int y = 0; y < image->h; ++y) {
		const byte* row = (const byte*)image->pixels + y * image->pitch;
		for (int x = 0; x < image->w; ++x) {
			if (row[x] != 0 && (row[x] < first_pixel || row[x] > last_pixel)) return false;
		}
	}
	return true;
}

// DOS ORs the shadow's image onto the screen, then XORs it xor_offset pixels to the right. Both work on colour
// numbers. In VGA those include the image's palette row, which cancels out where the two overlap.
void draw_shadow_image(image_type* image, int xpos, int ypos, int xor_offset) {
	byte* numbers = get_color_numbers(current_target_surface);
	SDL_Rect rect = {xpos, ypos, image->w + xor_offset, image->h};
	SDL_Rect visible;
	if (!get_visible_rect(current_target_surface, &rect, &visible)) return;

	SDL_Color colors[256];
	for (int i = 0; i < 256; ++i) {
		colors[i] = (SDL_Color){palette[i].r << 2, palette[i].g << 2, palette[i].b << 2, SDL_ALPHA_OPAQUE};
	}
	int palette_row = get_image_palette_row(image);
	const SDL_Palette* image_palette = SDL_GetSurfacePalette(image);
	int first_pixel = graphics_mode == gmMcgaVga ? 0 : 16;
	for (int i = 1; i < 16 && first_pixel + i < image_palette->ncolors; ++i) {
		colors[palette_row * 16 + i] = image_palette->colors[first_pixel + i];
	}

	for (int y = visible.y; y < visible.y + visible.h; ++y) {
		const byte* source = (const byte*)image->pixels + (y - ypos) * image->pitch;
		for (int x = visible.x; x < visible.x + visible.w; ++x) {
			int or_x = x - xpos;
			int xor_x = or_x - xor_offset;
			byte or_number = or_x < image->w ? image_pixel_to_color_number(source[or_x], palette_row) : 0;
			byte xor_number = xor_x >= 0 ? image_pixel_to_color_number(source[xor_x], palette_row) : 0;
			if (or_number == 0 && xor_number == 0) continue;
			byte* target = numbers != NULL ? numbers + y * current_target_surface->w + x : NULL;
			byte number = ((target != NULL ? *target : 0) | or_number) ^ xor_number;
			if (target != NULL) *target = number;
			SDL_Color color = colors[number];
			SDL_WriteSurfacePixel(current_target_surface, x, y, color.r, color.g, color.b, SDL_ALPHA_OPAQUE);
		}
	}
}

// The SNES game adds a gray to the background instead: the walls show through the shadow, and its black outline disappears.
// Each gray is for a part of the body, which has its own pixel values in data/snes.
void draw_snes_shadow_image(image_type* image, int chtab_id, int xpos, int ypos) {
	enum { cloth = 10 << 3, vest = 15 << 3, skin = 25 << 3, brightest = 31 << 3 };
	static const byte kid_grays[16] = {0, skin, skin, skin, cloth, skin, cloth, cloth, cloth, skin, skin, skin, 0, vest, vest, skin};
	// The fighting images have the same pixel value for the vest and the trousers.
	static const byte fight_grays[16] = {0, skin, skin, skin, cloth, skin, cloth, cloth, cloth, skin, skin, skin, 0, skin, skin, skin};
	const byte* grays = chtab_id == id_chtab_2_kid ? kid_grays : fight_grays;
	SDL_Rect rect = {xpos, ypos, image->w, image->h};
	SDL_Rect visible;
	if (!get_visible_rect(current_target_surface, &rect, &visible)) return;
	for (int y = visible.y; y < visible.y + visible.h; ++y) {
		const byte* source = (const byte*)image->pixels + (y - ypos) * image->pitch;
		for (int x = visible.x; x < visible.x + visible.w; ++x) {
			int gray = grays[source[x - xpos] & 0x0F];
			if (gray == 0) continue;
			Uint8 r, g, b;
			SDL_ReadSurfacePixel(current_target_surface, x, y, &r, &g, &b, NULL);
			SDL_WriteSurfacePixel(current_target_surface, x, y, MIN(r + gray, brightest), MIN(g + gray, brightest),
			                      MIN(b + gray, brightest), SDL_ALPHA_OPAQUE);
		}
	}
}

#ifdef USE_COLORED_TORCHES
void draw_colored_torch(int color, SDL_Surface* image, int xpos, int ypos) {
	if (!SDL_SetSurfaceColorKey(image, true, 0)) {
		sdlperror("draw_colored_torch: SDL_SetSurfaceColorKey");
		quit(1);
	}

	SDL_Surface* colored_image = SDL_ConvertSurface(image, SDL_PIXELFORMAT_ARGB8888);
	if (!colored_image) {
		sdlperror("draw_colored_torch: SDL_ConvertSurface");
		quit(1);
	}
	copy_native_image_properties(image, colored_image);
	SDL_SetSurfaceBlendMode(colored_image, SDL_BLENDMODE_NONE);

	if (!SDL_LockSurface(colored_image)) {
		sdlperror("draw_colored_torch: SDL_LockSurface");
		quit(1);
	}

	int w = colored_image->w;
	int h = colored_image->h;
	int iRed = ((color >> 4) & 3) * 85;
	int iGreen = ((color >> 2) & 3) * 85;
	int iBlue = ((color >> 0) & 3) * 85;
	uint32_t old_color = SDL_MapRGB(SDL_GetPixelFormatDetails(colored_image->format), NULL, 0xFC, 0x84, 0x00) & 0xFFFFFF; // the orange in the flame
	uint32_t new_color = SDL_MapRGB(SDL_GetPixelFormatDetails(colored_image->format), NULL, iRed, iGreen, iBlue) & 0xFFFFFF;
	int stride = colored_image->pitch;
	for (int y = 0; y < h; ++y) {
		uint32_t* pixel_ptr = (uint32_t*) ((byte*)colored_image->pixels + stride * y);
		for (int x = 0; x < w; ++x) {
			if ((*pixel_ptr & 0xFFFFFF) == old_color) {
				// set RGB but leave alpha
				*pixel_ptr = (*pixel_ptr & 0xFF000000) | new_color;
			}
			++pixel_ptr;
		}
	}
	SDL_UnlockSurface(colored_image);

	method_6_blit_img_to_scr(colored_image, xpos, ypos, blitters_0_no_transp);
	SDL_Rect image_rect = {0, 0, w, h};
	draw_color_numbers(current_target_surface, image, &image_rect, xpos, ypos, false, -1);
	SDL_DestroySurface(colored_image);
}
#endif

image_type* method_6_blit_img_to_scr(image_type* image, int xpos, int ypos, int blit) {
	if (image == NULL) {
		printf("method_6_blit_img_to_scr: image == NULL\n");
		//quit(1);
		return NULL;
	}

	if (blit == blitters_9_black) {
		method_3_blit_mono(image, xpos, ypos, blitters_9_black, 0);
		return image;
	}

	SDL_Rect src_rect = {0, 0, image->w, image->h};
	int scale = is_native_resolution_image(image) ? 1 : get_render_scale();
	SDL_Rect dest_rect = {xpos * get_render_scale(), ypos * get_render_scale(), image->w * scale, image->h * scale};

	if (blit == blitters_3_xor) {
		blit_xor(current_target_surface, &dest_rect, image, &src_rect);
		return image;
	}

#ifdef USE_COLORED_TORCHES
	if (blit >= blitters_colored_flame && blit <= blitters_colored_flame_last) {
		draw_colored_torch(blit - blitters_colored_flame, image, xpos, ypos);
		return image;
	}
#endif

	SDL_SetSurfaceBlendMode(image, SDL_BLENDMODE_NONE);
	SDL_SetSurfaceColorKey(image, false, 0);
	SDL_SetSurfaceAlphaMod(image, 255);

	if (blit == blitters_0_no_transp) {
		SDL_SetSurfaceColorKey(image, false, 0);
	} else if (SDL_ISPIXELFORMAT_ALPHA(image->format)) {
		// RGBA images (truecolour PNGs) are transparent through their alpha.
		SDL_SetSurfaceBlendMode(image, SDL_BLENDMODE_BLEND);
	} else {
		SDL_SetSurfaceColorKey(image, true, 0);
	}
	draw_color_numbers(current_target_surface, image, &src_rect, dest_rect.x, dest_rect.y, blit != blitters_0_no_transp, -1);
	if (get_render_scale() != 1) {
		blit_image_scaled_for_renderer(image, &src_rect, current_target_surface, xpos, ypos);
	} else if (!SDL_BlitSurface(image, &src_rect, current_target_surface, &dest_rect)) {
		sdlperror("method_6_blit_img_to_scr: SDL_BlitSurface 2247");
		//quit(1);
	}
	/*
		if (!SDL_SetSurfaceAlphaMod(image, 0)) {
			sdlperror("method_6_blit_img_to_scr: SDL_SetAlpha");
			quit(1);
		}
	*/
	return image;
}

#ifndef USE_COMPAT_TIMER
int fps = BASE_FPS;
float milliseconds_per_tick = (1000.0f / (BASE_FPS * 1.0f));
Uint64 timer_last_counter[NUM_TIMERS];
#endif
int wait_time[NUM_TIMERS];


#ifdef USE_COMPAT_TIMER
Uint32 timer_callback(void* param, SDL_TimerID id, Uint32 interval) {
	SDL_Event event;
	memset(&event, 0, sizeof(event));
	event.type = SDL_EVENT_USER;
	event.user.code = userevent_TIMER;
	event.user.data1 = param;
	SDL_PushEvent(&event);
	return interval;
}
#endif

void reset_timer(int timer_index) {
#ifndef USE_COMPAT_TIMER
	timer_last_counter[timer_index] = SDL_GetPerformanceCounter();
#endif
}

double get_ticks_per_sec(int timer_index) {
	return (double) fps / wait_time[timer_index];
}

void recalculate_feather_fall_timer(double previous_ticks_per_second, double ticks_per_second) {
	if (is_feather_fall <= MAX(previous_ticks_per_second, ticks_per_second) ||
	        previous_ticks_per_second == ticks_per_second) {
		return;
	}
	// there are more ticks per second in base mode vs fight mode so
	// feather fall length needs to be recalculated
	is_feather_fall = is_feather_fall / previous_ticks_per_second * ticks_per_second;
}

void set_timer_length(int timer_index, int length) {
	if (!fixes->fix_quicksave_during_feather) {
		wait_time[timer_index] = length;
		return;
	}
	if (is_feather_fall == 0 ||
	        wait_time[timer_index] < custom->base_speed ||
	        wait_time[timer_index] > custom->fight_speed) {
		wait_time[timer_index] = length;
		return;
	}
	double previous_ticks_per_second, ticks_per_second;
	previous_ticks_per_second = get_ticks_per_sec(timer_index);
	wait_time[timer_index] = length;
	ticks_per_second = get_ticks_per_sec(timer_index);
	recalculate_feather_fall_timer(previous_ticks_per_second, ticks_per_second);
}

void start_timer(int timer_index, int length) {
#ifdef USE_REPLAY
	if (replaying && skipping_replay) return;
#endif
#ifndef USE_COMPAT_TIMER
	timer_last_counter[timer_index] = SDL_GetPerformanceCounter();
#endif
	wait_time[timer_index] = length;
}

void toggle_fullscreen(void) {
	uint32_t flags = SDL_GetWindowFlags(window_);
	if (flags & SDL_WINDOW_FULLSCREEN) {
		SDL_SetWindowFullscreen(window_, false);
		SDL_ShowCursor();
	} else {
		SDL_SetWindowFullscreen(window_, true);
		SDL_HideCursor();
	}
}

bool ignore_tab = false;

void process_events() {
	// Process all events in the queue.
	// Previously, this procedure would wait for *one* event and process it, then return.
	// Much like the x86 HLT instruction.
	// (We still want to process all events in the queue. For instance, there might be
	// simultaneous SDL2 KEYDOWN and TEXTINPUT events.)
	SDL_Event event;
	while (SDL_PollEvent(&event) == 1) { // while there are still events to be processed
		switch (event.type) {
			case SDL_EVENT_KEY_DOWN: {
				int modifier = event.key.mod;
				int scancode = event.key.scancode;

				// Handle these separately, so they won't interrupt things that are usually interrupted by a keypress. (pause, cutscene)
#ifdef USE_FAST_FORWARD
				if (scancode == SDL_SCANCODE_GRAVE) {
					init_timer(BASE_FPS * FAST_FORWARD_RATIO); // fast-forward on
					audio_speed = FAST_FORWARD_RATIO;
					break;
				}
#endif
#ifdef USE_SCREENSHOT
				if (scancode == SDL_SCANCODE_F12) {
					if (modifier & SDL_KMOD_SHIFT) {
						save_level_screenshot((modifier & SDL_KMOD_CTRL) != 0);
					} else {
						save_screenshot();
					}
				} else
#endif
#ifdef USE_MENU
					if (escape_key_suppressed &&
					        (scancode == SDL_SCANCODE_BACKSPACE || (enable_pause_menu && scancode == SDL_SCANCODE_ESCAPE))
					   ) {
						break; // Prevent repeated keystrokes opening/closing the menu as long as the key is held down.
					} else
#endif
						if ((modifier & SDL_KMOD_ALT) &&
						        scancode == SDL_SCANCODE_RETURN) {
							// Only if the Enter key was pressed down right now.
							if ((key_states[scancode] & KEYSTATE_HELD) == 0) {
								// Alt+Enter: toggle fullscreen mode
								toggle_fullscreen();
								key_states[scancode] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
							}
						} else {
							last_any_key_scancode = scancode; // for showmessage_any_key
							key_states[scancode] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
							switch (scancode) {
								// Keys that are ignored by themselves:
								case SDL_SCANCODE_LCTRL:
								case SDL_SCANCODE_LSHIFT:
								case SDL_SCANCODE_LALT:
								case SDL_SCANCODE_LGUI:
								case SDL_SCANCODE_RCTRL:
								case SDL_SCANCODE_RSHIFT:
								case SDL_SCANCODE_RALT:
								case SDL_SCANCODE_RGUI:
								case SDL_SCANCODE_CAPSLOCK:
								case SDL_SCANCODE_SCROLLLOCK:
								case SDL_SCANCODE_NUMLOCKCLEAR:
								case SDL_SCANCODE_APPLICATION:
								case SDL_SCANCODE_PRINTSCREEN:
								case SDL_SCANCODE_VOLUMEUP:
								case SDL_SCANCODE_VOLUMEDOWN:
								case SDL_SCANCODE_MUTE:
								case SDL_SCANCODE_PAUSE:
									break;

								default:
									// If Alt is held down from Alt+Tab: ignore it until it's released.
									if (scancode == SDL_SCANCODE_TAB && ignore_tab) break;

									last_key_scancode = scancode;
									if (modifier & SDL_KMOD_SHIFT) last_key_scancode |= WITH_SHIFT;
									if (modifier & SDL_KMOD_CTRL ) last_key_scancode |= WITH_CTRL ;
									if (modifier & SDL_KMOD_ALT  ) last_key_scancode |= WITH_ALT  ;
							}

#ifdef USE_AUTO_INPUT_MODE
							switch (scancode) {
								// Keys that are used for keyboard control:
								case SDL_SCANCODE_LSHIFT:
								case SDL_SCANCODE_RSHIFT:
								case SDL_SCANCODE_LEFT:
								case SDL_SCANCODE_RIGHT:
								case SDL_SCANCODE_UP:
								case SDL_SCANCODE_DOWN:
								case SDL_SCANCODE_CLEAR:
								case SDL_SCANCODE_HOME:
								case SDL_SCANCODE_PAGEUP:
								case SDL_SCANCODE_KP_2:
								case SDL_SCANCODE_KP_4:
								case SDL_SCANCODE_KP_5:
								case SDL_SCANCODE_KP_6:
								case SDL_SCANCODE_KP_7:
								case SDL_SCANCODE_KP_8:
								case SDL_SCANCODE_KP_9:
									if (!is_keyboard_mode) {
										is_keyboard_mode = 1;
										is_joyst_mode = 0;
									}
							}
#endif
						}
				break;
			}
			case SDL_EVENT_KEY_UP:
				// If Alt was held down from Alt+Tab but now it's released: stop ignoring Tab.
				if (event.key.scancode == SDL_SCANCODE_TAB && ignore_tab) ignore_tab = false;

#ifdef USE_FAST_FORWARD
				if (event.key.scancode == SDL_SCANCODE_GRAVE) {
					init_timer(BASE_FPS); // fast-forward off
					audio_speed = 1;
					break;
				}
#endif

				key_states[event.key.scancode] &= ~KEYSTATE_HELD;
#ifdef USE_MENU
				// Prevent repeated keystrokes opening/closing the menu as long as the key is held down.
				if (event.key.scancode == SDL_SCANCODE_BACKSPACE || event.key.scancode == SDL_SCANCODE_ESCAPE) {
					escape_key_suppressed = false;
				}
#endif
				break;
			case SDL_EVENT_GAMEPAD_AXIS_MOTION:
				if (event.gaxis.axis < 6) {
					joy_axis[event.gaxis.axis] = event.gaxis.value;
					if (abs(event.gaxis.value) > abs(joy_axis_max[event.gaxis.axis]))
						joy_axis_max[event.gaxis.axis] = event.gaxis.value;

#ifdef USE_AUTO_INPUT_MODE
					if (!is_joyst_mode && (event.gaxis.value >= joystick_threshold || event.gaxis.value <= -joystick_threshold)) {
						is_joyst_mode = 1;
						is_keyboard_mode = 0;
					}
#endif
				}
				break;
			case SDL_EVENT_GAMEPAD_ADDED:
				SDL_OpenGamepad(event.gdevice.which);
				if (gamecontrollerdb_file[0] != '\0') {
					SDL_AddGamepadMappingsFromFile(gamecontrollerdb_file);
				}
				is_joyst_mode = 1;
				using_sdl_joystick_interface = 0;
				break;
			case SDL_EVENT_GAMEPAD_REMOVED:
				if (sdl_controller_ == SDL_GetGamepadFromID(event.gdevice.which)) {
					sdl_controller_ = NULL;
					is_joyst_mode = 0;
					is_keyboard_mode = 1;
				}
				SDL_CloseGamepad(SDL_GetGamepadFromID(event.gdevice.which));
				break;
			case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
				//Make sure sdl_controller_ always points to the active controller
				sdl_controller_ = SDL_GetGamepadFromID(event.gdevice.which);
#ifdef USE_AUTO_INPUT_MODE
				if (!is_joyst_mode) {
					is_joyst_mode = 1;
					is_keyboard_mode = 0;
				}
#endif
				switch (event.gbutton.button) {
					case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
						joy_button_states[JOYINPUT_DPAD_LEFT] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						break; // left
					case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
						joy_button_states[JOYINPUT_DPAD_RIGHT] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						break; // right
					case SDL_GAMEPAD_BUTTON_DPAD_UP:
						joy_button_states[JOYINPUT_DPAD_UP] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						break; // up
					case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
						joy_button_states[JOYINPUT_DPAD_DOWN] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						break; // down

					case SDL_GAMEPAD_BUTTON_SOUTH:
						joy_button_states[JOYINPUT_A] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						break; /*** A (down) ***/
					case SDL_GAMEPAD_BUTTON_NORTH:
						joy_button_states[JOYINPUT_Y] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						break; /*** Y (up) ***/
					case SDL_GAMEPAD_BUTTON_WEST:
						joy_button_states[JOYINPUT_X] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						break; /*** X (Shift) ***/
					case SDL_GAMEPAD_BUTTON_EAST:
						joy_button_states[JOYINPUT_B] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						break; /*** B (unused) ***/

					case SDL_GAMEPAD_BUTTON_START:
					case SDL_GAMEPAD_BUTTON_BACK:
						if(event.gbutton.button == SDL_GAMEPAD_BUTTON_START)
							joy_button_states[JOYINPUT_START] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
						else if(event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK)
							joy_button_states[JOYINPUT_BACK] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;
#ifdef USE_MENU
						last_key_scancode = SDL_SCANCODE_BACKSPACE;  /*** bring up pause menu ***/
#else
						last_key_scancode = SDL_SCANCODE_ESCAPE;  /*** back (pause game) ***/
#endif
						break;

					default:
						break;
				}
				break;
			case SDL_EVENT_GAMEPAD_BUTTON_UP:
				switch (event.gbutton.button) {
					case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
						joy_button_states[JOYINPUT_DPAD_LEFT] &= ~KEYSTATE_HELD;
						break; // left
					case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
						joy_button_states[JOYINPUT_DPAD_RIGHT] &= ~KEYSTATE_HELD;
						break; // right
					case SDL_GAMEPAD_BUTTON_DPAD_UP:
						joy_button_states[JOYINPUT_DPAD_UP] &= ~KEYSTATE_HELD;
						break; // up
					case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
						joy_button_states[JOYINPUT_DPAD_DOWN] &= ~KEYSTATE_HELD;
						break; // down

					case SDL_GAMEPAD_BUTTON_SOUTH:
						joy_button_states[JOYINPUT_A] &= ~KEYSTATE_HELD;
						break; /*** A (down) ***/
					case SDL_GAMEPAD_BUTTON_NORTH:
						joy_button_states[JOYINPUT_Y] &= ~KEYSTATE_HELD;
						break; /*** Y (up) ***/
					case SDL_GAMEPAD_BUTTON_WEST:
						joy_button_states[JOYINPUT_X] &= ~KEYSTATE_HELD;
						break; /*** X (Shift) ***/
					case SDL_GAMEPAD_BUTTON_EAST:
						joy_button_states[JOYINPUT_B] &= ~KEYSTATE_HELD;
						break; /*** B (unused) ***/

					case SDL_GAMEPAD_BUTTON_START:
						joy_button_states[JOYINPUT_START] &= ~KEYSTATE_HELD;
						break;
					case SDL_GAMEPAD_BUTTON_BACK:
						joy_button_states[JOYINPUT_BACK] &= ~KEYSTATE_HELD;
						break;

					default:
						break;
				}
				break;
			case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
			case SDL_EVENT_JOYSTICK_BUTTON_UP:
			case SDL_EVENT_JOYSTICK_AXIS_MOTION:
				// Only handle the event if the joystick is incompatible with the SDL_Gamepad interface.
				// (Otherwise it will interfere with the normal action of the SDL_Gamepad API.)
				if (!using_sdl_joystick_interface) {
					break;
				}
				if (event.type == SDL_EVENT_JOYSTICK_AXIS_MOTION) {
					int axis = -1;
					if (event.jaxis.axis == SDL_JOYSTICK_X_AXIS) {
						axis = SDL_GAMEPAD_AXIS_LEFTX;
					} else if (event.jaxis.axis == SDL_JOYSTICK_Y_AXIS) {
						axis = SDL_GAMEPAD_AXIS_LEFTY;
					}
					if (axis == -1)
						break;
					joy_axis[axis] = event.jaxis.value;
					if (abs(event.jaxis.value) > abs(joy_axis_max[axis]))
						joy_axis_max[axis] = event.jaxis.value;

					// Disregard SDL_EVENT_JOYSTICK_AXIS_MOTION events within joystick 'dead zone'
					int joy_x = joy_axis[SDL_GAMEPAD_AXIS_LEFTX];
					int joy_y = joy_axis[SDL_GAMEPAD_AXIS_LEFTY];
					if ((dword)(joy_x * joy_x) + (dword)(joy_y * joy_y) < (dword)(joystick_threshold * joystick_threshold)) {
						break;
					}
				}
#ifdef USE_AUTO_INPUT_MODE
				if (!is_joyst_mode) {
					is_joyst_mode = 1;
					is_keyboard_mode = 0;
				}
#endif
				if (event.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN) {
					if      (event.jbutton.button == SDL_JOYSTICK_BUTTON_Y)   joy_button_states[JOYINPUT_Y] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW; // Y (up)
					else if (event.jbutton.button == SDL_JOYSTICK_BUTTON_X)   joy_button_states[JOYINPUT_X] |= KEYSTATE_HELD | KEYSTATE_HELD_NEW;    // X (Shift)
				} else if (event.type == SDL_EVENT_JOYSTICK_BUTTON_UP) {
					if      (event.jbutton.button == SDL_JOYSTICK_BUTTON_Y)   joy_button_states[JOYINPUT_Y] &= ~KEYSTATE_HELD;  // Y (up)
					else if (event.jbutton.button == SDL_JOYSTICK_BUTTON_X)   joy_button_states[JOYINPUT_X] &= ~KEYSTATE_HELD;    // X (Shift)
				}
				break;

			case SDL_EVENT_TEXT_INPUT:
				last_text_input = event.text.text[0]; // UTF-8 formatted char text input

				// Make the +/- keys work on the main keyboard, on any keyboard layout.
				// We check SDL_EVENT_TEXT_INPUT instead of SDL_EVENT_KEY_DOWN.
				// If '+' is on Shift+something then we can't detect it in SDL_EVENT_KEY_DOWN,
				// because event.key.key only tells us what character would the key type without shift.
				switch (last_text_input) {
					case '-':
						last_key_scancode = SDL_SCANCODE_KP_MINUS;
						break;
					case '+':
						last_key_scancode = SDL_SCANCODE_KP_PLUS;
						break;
				}

				break;
#ifdef __amigaos4__
			case SDL_EVENT_WINDOW_MINIMIZED: /* pause game */
				if (!is_menu_shown) {
					last_key_scancode = SDL_SCANCODE_BACKSPACE;
				}
				break;
			case SDL_EVENT_WINDOW_RESTORED: /* show "game paused/menu" */
				update_screen();
				break;
#endif
			case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
				window_resized();
			// fallthrough!
			//case SDL_EVENT_WINDOW_MOVED:
			//case SDL_EVENT_WINDOW_RESTORED:
			case SDL_EVENT_WINDOW_EXPOSED:
				update_screen();
				break;
			case SDL_EVENT_WINDOW_FOCUS_GAINED: {
				// If Alt is held down from Alt+Tab: ignore it until it's released.
				const bool* state = SDL_GetKeyboardState(NULL);
				if (state[SDL_SCANCODE_TAB]) ignore_tab = true;
			}
			break;
			case SDL_EVENT_USER:
				if (event.user.code == userevent_TIMER /*&& event.user.data1 == (void*)timer_index*/) {
#ifdef USE_COMPAT_TIMER
					for (int index = 0; index < NUM_TIMERS; ++index) {
						if (wait_time[index] > 0) --wait_time[index];
					}
#endif
				} else if (event.user.code == userevent_SOUND) {
					//sound_timer = 0;
					//stop_sounds();
				}
				break;
#ifdef USE_MENU
			case SDL_EVENT_MOUSE_BUTTON_DOWN:
				switch(event.button.button) {
					case SDL_BUTTON_LEFT:
						if (!is_menu_shown) {
							last_key_scancode = SDL_SCANCODE_BACKSPACE;
						} else {
							mouse_clicked = true;
						}
						break;
					case SDL_BUTTON_RIGHT:
					case SDL_BUTTON_X1: // 'Back' button (on mice that have these extra buttons).
						mouse_button_clicked_right = true;
						break;
					default:
						break;
				}

				break;
			case SDL_EVENT_MOUSE_WHEEL:
				if (is_menu_shown) {
#if SDL_VERSION_ATLEAST(3, 2, 12)
					// Touchpads send fractions of a step; integer_y adds them up into whole steps.
					menu_control_scroll_y = -event.wheel.integer_y;
#else
					menu_control_scroll_y = -(int)event.wheel.y;
#endif
				}
				break;
#endif
			case SDL_EVENT_QUIT:
#ifdef USE_MENU
				if (is_menu_shown) {
					menu_was_closed();
				}
#endif
				quit(0);
				break;
		}
	}
}

void idle() {
	process_events();
	update_screen();
}

void do_simple_wait(int timer_index) {
#ifdef USE_REPLAY
	if ((replaying && skipping_replay) || is_validate_mode) return;
#endif
	update_screen();
	while (! has_timer_stopped(timer_index)) {
		SDL_Delay(1);
		process_events();
	}
}

word word_1D63A = 1;
int do_wait(int timer_index) {
#ifdef USE_REPLAY
	if ((replaying && skipping_replay) || is_validate_mode) return 0;
#endif
	update_screen();
	while (! has_timer_stopped(timer_index)) {
		SDL_Delay(1);
		process_events();
		int key = do_paused();
		if (key != 0 && (word_1D63A != 0 || key == 0x1B)) return 1;
	}
	return 0;
}

#ifdef USE_COMPAT_TIMER
SDL_TimerID global_timer = 0;
#endif
// seg009:78E9
void init_timer(int frequency) {
	perf_frequency = SDL_GetPerformanceFrequency();
#ifndef USE_COMPAT_TIMER
	fps = frequency;
	milliseconds_per_tick = 1000.0f / (float)fps;
	perf_counters_per_tick = perf_frequency / fps;
	milliseconds_per_counter = 1000.0f / perf_frequency;
#else
	global_timer = SDL_AddTimer(1000 / frequency, timer_callback, NULL);
	if (global_timer != 0) {
		if (!SDL_RemoveTimer(global_timer)) {
			sdlperror("init_timer: SDL_RemoveTimer");
		}
	}
	if (global_timer == 0) {
		sdlperror("init_timer: SDL_AddTimer");
		quit(1);
	}
#endif
}

// seg009:35F6
void set_clip_rect(const rect_type* rect) {
	SDL_Rect clip_rect;
	rect_to_sdlrect(rect, &clip_rect);
	SDL_SetSurfaceClipRect(current_target_surface, &clip_rect);
}

// seg009:365C
void reset_clip_rect() {
	SDL_SetSurfaceClipRect(current_target_surface, NULL);
}

#ifdef USE_FLASH
// The flash recolours only colour 0: a pixel of another black colour number stays black.
static void restore_other_blacks(void) {
	const byte* numbers = get_color_numbers(offscreen_surface);
	if (numbers == NULL) return;
	for (int y = 0; y < offscreen_surface->h; ++y) {
		int target_y = upside_down ? offscreen_surface->h - 1 - y : y;
		for (int x = 0; x < offscreen_surface->w; ++x) {
			if (numbers[y * offscreen_surface->w + x] == 0) continue;
			Uint8 r, g, b;
			SDL_ReadSurfacePixel(offscreen_surface, x, y, &r, &g, &b, NULL);
			if (r == 0 && g == 0 && b == 0) {
				SDL_WriteSurfacePixel(onscreen_surface_, x, target_y, 0, 0, 0, SDL_ALPHA_OPAQUE);
			}
		}
	}
}

// The line of hit points and texts below offscreen_surface's area flashes too. It is only on the screen, so it is
// saved here during the flash.
static void flash_bottom_line(int color, Uint32 rgb_color) {
	static SDL_Surface* saved_line = NULL;
	SDL_Rect rect = {0, offscreen_surface->h, onscreen_surface_->w, onscreen_surface_->h - offscreen_surface->h};
	if (rect.h <= 0 || (saved_line == NULL && color == 0)) return;
	if (saved_line == NULL) {
		saved_line = SDL_CreateSurface(rect.w, rect.h, onscreen_surface_->format);
		if (saved_line == NULL || !SDL_BlitSurface(onscreen_surface_, &rect, saved_line, NULL)) {
			sdlperror("flash_bottom_line: save");
			quit(1);
		}
		Uint32 black_key = SDL_MapRGB(SDL_GetPixelFormatDetails(saved_line->format), NULL, 0, 0, 0);
		SDL_SetSurfaceColorKey(saved_line, true, black_key);
	}
	safe_SDL_FillSurfaceRect(onscreen_surface_, &rect, rgb_color);
	SDL_BlitSurface(saved_line, NULL, onscreen_surface_, &rect);
	if (color == 0) {
		SDL_DestroySurface(saved_line);
		saved_line = NULL;
	}
}
#endif

// seg009:1983
void set_bg_attr(int vga_pal_index, int hc_pal_index) {
	// stub
#ifdef USE_FLASH
	//palette[vga_pal_index] = vga_palette[hc_pal_index];
	if (!enable_flash) return;
	if (vga_pal_index == 0) {
		/*
		if (!SDL_SetAlpha(offscreen_surface, SDL_SRCALPHA, 0)) {
			sdlperror("set_bg_attr: SDL_SetAlpha");
			quit(1);
		}
		*/
		// Make the black pixels transparent.
		// SDL3 colorkey matching is exact (includes alpha); hardcoded 0 won't match opaque black.
		// This is only relevant to 32-bit surfaces.
		Uint32 black_key = SDL_MapRGB(SDL_GetPixelFormatDetails(offscreen_surface->format), NULL, 0, 0, 0);
		if (!SDL_SetSurfaceColorKey(offscreen_surface, true, black_key)) {
			sdlperror("set_bg_attr: SDL_SetSurfaceColorKey");
			quit(1);
		}
		SDL_Rect rect = {0, 0, 0, 0};
		rect.w = offscreen_surface->w;
		rect.h = offscreen_surface->h;
		rgb_type palette_color = palette[hc_pal_index];
		// DOS takes the flash from the original 16 colors: only the blood uses the changed color 12.
		if (graphics_mode == gmMcgaVga && !uses_mac_graphics() && !uses_snes_graphics()) {
			palette_color = custom->vga_palette[hc_pal_index];
		}
		uint32_t rgb_color = SDL_MapRGB(SDL_GetPixelFormatDetails(onscreen_surface_->format), NULL, palette_color.r << 2, palette_color.g << 2, palette_color.b << 2) /*& 0xFFFFFF*/;
		//SDL_UpdateRect(onscreen_surface_, 0, 0, 0, 0);
		// First clear the screen with the color of the flash.
		if (!safe_SDL_FillSurfaceRect(onscreen_surface_, &rect, rgb_color)) {
			sdlperror("set_bg_attr: SDL_FillSurfaceRect");
			quit(1);
		}
		//SDL_UpdateRect(onscreen_surface_, 0, 0, 0, 0);
		if (upside_down) {
			flip_screen(offscreen_surface);
		}
		// Then draw the offscreen image onto it.
		copy_text_mask(offscreen_surface, &rect, onscreen_surface_, &rect, false);
		if (!SDL_BlitSurface(offscreen_surface, &rect, onscreen_surface_, &rect)) {
			sdlperror("set_bg_attr: SDL_BlitSurface");
			quit(1);
		}
#ifdef USE_LIGHTING
		if (hc_pal_index == 0) update_lighting(&rect_top);
#endif
		if (upside_down) {
			flip_screen(offscreen_surface);
		}
		if (hc_pal_index != 0) restore_other_blacks();
		flash_bottom_line(hc_pal_index, rgb_color);
		// And show it!
		SDL_SetRenderVSync(renderer_, 1);
		vsync_updates_left = 2;
		update_screen();
		// Give some time to show the flash.
		//SDL_Flip(onscreen_surface_);
//		if (hc_pal_index != 0) SDL_Delay(2*(1000/60));
		//SDL_Flip(onscreen_surface_);
		/*
		if (!SDL_SetAlpha(offscreen_surface, 0, 0)) {
			sdlperror("set_bg_attr: SDL_SetAlpha");
			quit(1);
		}
		*/
		if (!SDL_SetSurfaceColorKey(offscreen_surface, 0, 0)) {
			sdlperror("set_bg_attr: SDL_SetSurfaceColorKey");
			quit(1);
		}
	}
#endif // USE_FLASH
}

// seg009:07EB
rect_type* offset4_rect_add(rect_type* dest, const rect_type* source, int d_left, int d_top, int d_right, int d_bottom) {
	*dest = *source;
	dest->left += d_left;
	dest->top += d_top;
	dest->right += d_right;
	dest->bottom += d_bottom;
	return dest;
}

// seg009:3AA5
rect_type* offset2_rect(rect_type* dest, const rect_type* source, int delta_x, int delta_y) {
	dest->top    = source->top    + delta_y;
	dest->left   = source->left   + delta_x;
	dest->bottom = source->bottom + delta_y;
	dest->right  = source->right  + delta_x;
	return dest;
}

// The EGA fade: every 5th row of the screen from the source (black without one), in 5 passes of 4 ticks.
void ega_wipe(surface_type* source_surface) {
	surface_type* old_target = current_target_surface;
	current_target_surface = onscreen_surface_;
	for (int pass = 0; pass < 5; ++pass) {
		start_timer(timer_0, 4);
		for (int top = pass; top < screen_rect.bottom; top += 5) {
			rect_type row = {top, screen_rect.left, top + 1, screen_rect.right};
			if (source_surface != NULL) {
				method_1_blit_rect(onscreen_surface_, source_surface, &row, &row, blitters_0_no_transp);
			} else {
				draw_rect(&row, color_0_black);
			}
		}
		do_wait(timer_0);
	}
	current_target_surface = old_target;
}

#ifdef USE_FADE
// seg009:19EF
void fade_in_2(surface_type* source_surface, int which_rows) {
	palette_fade_type* palette_buffer;
	if (graphics_mode == gmMcgaVga) {
		palette_buffer = make_pal_buffer_fadein(source_surface, which_rows, 2);
		while (fade_in_frame(palette_buffer) == 0) {
			process_events(); // modified
			do_paused();
		}
		pal_restore_free_fadein(palette_buffer);
	} else {
		ega_wipe(source_surface);
	}
}

// seg009:1A51
palette_fade_type* make_pal_buffer_fadein(surface_type* source_surface, int which_rows, int wait_time) {
	palette_fade_type* palette_buffer;
	palette_buffer = (palette_fade_type*) malloc(sizeof(palette_fade_type));
	palette_buffer->which_rows = which_rows;
	palette_buffer->wait_time = wait_time;
	palette_buffer->fade_pos = 0x40;
	palette_buffer->proc_restore_free = &pal_restore_free_fadein;
	palette_buffer->proc_fade_frame = &fade_in_frame;
	read_palette_256(palette_buffer->original_pal);
	memcpy(palette_buffer->faded_pal, palette_buffer->original_pal, sizeof(palette_buffer->faded_pal));
	for (word curr_row = 0, curr_row_mask = 1; curr_row < 0x10; ++curr_row, curr_row_mask <<= 1) {
		if (which_rows & curr_row_mask) {
			memset(palette_buffer->faded_pal + (curr_row << 4), 0, sizeof(rgb_type[0x10]));
			set_pal_arr(curr_row << 4, 0x10, NULL);
		}
	}
	//method_1_blit_rect(onscreen_surface_, source_surface, &screen_rect, &screen_rect, 0);
	// for RGB
	//method_5_rect(&screen_rect, 0, color_0_black);
	// Every fade frame redraws the whole screen from offscreen_surface.
	copy_text_mask(offscreen_surface, NULL, onscreen_surface_, NULL, false);
	return palette_buffer;
}

// seg009:1B64
void pal_restore_free_fadein(palette_fade_type* palette_buffer) {
	set_pal_256(palette_buffer->original_pal);
	free(palette_buffer);
	// for RGB
	method_1_blit_rect(onscreen_surface_, offscreen_surface, &screen_rect, &screen_rect, 0);
}

// seg009:1B88
int fade_in_frame(palette_fade_type* palette_buffer) {
//	void* var_12;
	/**/start_timer(timer_1, palette_buffer->wait_time); // too slow?

	//printf("start ticks = %u\n",SDL_GetTicks());
	--palette_buffer->fade_pos;
	for (word start = 0, current_row_mask = 1; start < 0x100; start += 0x10, current_row_mask <<= 1) {
		if (palette_buffer->which_rows & current_row_mask) {
			//var_12 = palette_buffer->
			rgb_type* original_pal_ptr = palette_buffer->original_pal + start;
			rgb_type* faded_pal_ptr = palette_buffer->faded_pal + start;
			for (word column = 0; column < 0x10; ++column) {
				if (original_pal_ptr[column].r > palette_buffer->fade_pos) {
					++faded_pal_ptr[column].r;
				}
				if (original_pal_ptr[column].g > palette_buffer->fade_pos) {
					++faded_pal_ptr[column].g;
				}
				if (original_pal_ptr[column].b > palette_buffer->fade_pos) {
					++faded_pal_ptr[column].b;
				}
			}
		}
	}
	for (word start = 0, current_row_mask = 1; start < 0x100; start += 0x10, current_row_mask <<= 1) {
		if (palette_buffer->which_rows & current_row_mask) {
			set_pal_arr(start, 0x10, palette_buffer->faded_pal + start);
		}
	}

	int h = offscreen_surface->h;
	if (!SDL_LockSurface(onscreen_surface_)) {
		sdlperror("fade_in_frame: SDL_LockSurface");
		quit(1);
	}
	if (!SDL_LockSurface(offscreen_surface)) {
		sdlperror("fade_in_frame: SDL_LockSurface");
		quit(1);
	}
	int on_stride = onscreen_surface_->pitch;
	int off_stride = offscreen_surface->pitch;
	int fade_pos = palette_buffer->fade_pos;
	for (int y = 0; y < h; ++y) {
		byte* on_pixel_ptr = (byte*)onscreen_surface_->pixels + on_stride * y;
		byte* off_pixel_ptr = (byte*)offscreen_surface->pixels + off_stride * y;
		for (int x = 0; x < on_stride; ++x) {
			//if (*off_pixel_ptr > palette_buffer->fade_pos) *pixel_ptr += 4;
			int v = *off_pixel_ptr - fade_pos * 4;
			if (v < 0) v = 0;
			*on_pixel_ptr = v;
			++on_pixel_ptr;
			++off_pixel_ptr;
		}
	}
	SDL_UnlockSurface(onscreen_surface_);
	SDL_UnlockSurface(offscreen_surface);

	//SDL_UpdateRect(onscreen_surface_, 0, 0, 0, 0); // debug

	/**/do_simple_wait(1); // can interrupt fading of cutscene
	//do_wait(timer_1); // can interrupt fading of main title
	//printf("end ticks = %u\n",SDL_GetTicks());
	return palette_buffer->fade_pos == 0;
}

// seg009:1CC9
void fade_out_2(int rows) {
	palette_fade_type* palette_buffer;
	if (graphics_mode == gmMcgaVga) {
		palette_buffer = make_pal_buffer_fadeout(rows, 2);
		while (fade_out_frame(palette_buffer) == 0) {
			process_events(); // modified
			do_paused();
		}
		pal_restore_free_fadeout(palette_buffer);
	} else {
		ega_wipe(NULL);
	}
}

// seg009:1D28
palette_fade_type* make_pal_buffer_fadeout(int which_rows, int wait_time) {
	palette_fade_type* palette_buffer;
	palette_buffer = (palette_fade_type*) malloc(sizeof(palette_fade_type));
	palette_buffer->which_rows = which_rows;
	palette_buffer->wait_time = wait_time;
	palette_buffer->fade_pos = 00; // modified
	palette_buffer->proc_restore_free = &pal_restore_free_fadeout;
	palette_buffer->proc_fade_frame = &fade_out_frame;
	read_palette_256(palette_buffer->original_pal);
	memcpy(palette_buffer->faded_pal, palette_buffer->original_pal, sizeof(palette_buffer->faded_pal));
	// for RGB
	method_1_blit_rect(onscreen_surface_, offscreen_surface, &screen_rect, &screen_rect, 0);
	return palette_buffer;
}

// seg009:1DAF
void pal_restore_free_fadeout(palette_fade_type* palette_buffer) {
	surface_type* surface;
	surface = current_target_surface;
	current_target_surface = onscreen_surface_;
	draw_rect(&screen_rect, color_0_black);
	current_target_surface = surface;
	set_pal_256(palette_buffer->original_pal);
	free(palette_buffer);
	// for RGB
	method_5_rect(&screen_rect, 0, color_0_black);
}

// seg009:1DF7
int fade_out_frame(palette_fade_type* palette_buffer) {
	word finished_fading = 1;
	++palette_buffer->fade_pos; // modified
	/**/start_timer(timer_1, palette_buffer->wait_time); // too slow?
	for (word start = 0, current_row_mask = 1; start < 0x100; start += 0x10, current_row_mask <<= 1) {
		if (palette_buffer->which_rows & current_row_mask) {
			//var_12 = palette_buffer->
			//original_pal_ptr = palette_buffer->original_pal + start;
			rgb_type* faded_pal_ptr = palette_buffer->faded_pal + start;
			for (word column = 0; column < 0x10; ++column) {
				byte* curr_color_ptr = &faded_pal_ptr[column].r;
				if (*curr_color_ptr != 0) {
					--*curr_color_ptr;
					finished_fading = 0;
				}
				curr_color_ptr = &faded_pal_ptr[column].g;
				if (*curr_color_ptr != 0) {
					--*curr_color_ptr;
					finished_fading = 0;
				}
				curr_color_ptr = &faded_pal_ptr[column].b;
				if (*curr_color_ptr != 0) {
					--*curr_color_ptr;
					finished_fading = 0;
				}
			}
		}
	}
	for (word start = 0, current_row_mask = 1; start < 0x100; start += 0x10, current_row_mask <<= 1) {
		if (palette_buffer->which_rows & current_row_mask) {
			set_pal_arr(start, 0x10, palette_buffer->faded_pal + start);
		}
	}

	int h = offscreen_surface->h;
	if (!SDL_LockSurface(onscreen_surface_)) {
		sdlperror("fade_out_frame: SDL_LockSurface");
		quit(1);
	}
	if (!SDL_LockSurface(offscreen_surface)) {
		sdlperror("fade_out_frame: SDL_LockSurface");
		quit(1);
	}
	int on_stride = onscreen_surface_->pitch;
	int off_stride = offscreen_surface->pitch;
	int fade_pos = palette_buffer->fade_pos;
	for (int y = 0; y < h; ++y) {
		byte* on_pixel_ptr = (byte*)onscreen_surface_->pixels + on_stride * y;
		byte* off_pixel_ptr = (byte*)offscreen_surface->pixels + off_stride * y;
		for (int x = 0; x < on_stride; ++x) {
			//if (*pixel_ptr >= 4) *pixel_ptr -= 4;
			int v = *off_pixel_ptr - fade_pos * 4;
			if (v < 0) v = 0;
			*on_pixel_ptr = v;
			++on_pixel_ptr;
			++off_pixel_ptr;
		}
	}
	SDL_UnlockSurface(onscreen_surface_);
	SDL_UnlockSurface(offscreen_surface);

	do_simple_wait(timer_1); // can interrupt fading of cutscene
	return finished_fading;
}

// seg009:1F28
void read_palette_256(rgb_type* target) {
	for (int i = 0; i < 256; ++i) {
		target[i] = palette[i];
	}
}

// seg009:1F5E
void set_pal_256(rgb_type* source) {
	for (int i = 0; i < 256; ++i) {
		palette[i] = source[i];
	}
}
#endif // USE_FADE

void set_chtab_palette(chtab_type* chtab, byte* colors, int n_colors) {
	if (chtab != NULL) {
		SDL_Color* scolors = (SDL_Color*) malloc(n_colors * sizeof(SDL_Color));
		//printf("scolors\n",i);
		for (int i = 0; i < n_colors; ++i) {
			//printf("i=%d\n",i);
			scolors[i].r = *colors << 2;
			++colors;
			scolors[i].g = *colors << 2;
			++colors;
			scolors[i].b = *colors << 2;
			++colors;
			scolors[i].a = SDL_ALPHA_OPAQUE; // the SDL2 SDL_Color struct has an alpha component
		}

		// Color 0 of the palette data is not used, it is replaced by the background color.
		// Needed for correct alternate colors (v1.3) of level 8.
		scolors[0].r = scolors[0].g = scolors[0].b = 0;
		scolors[0].a = SDL_ALPHA_TRANSPARENT;

		//printf("setcolors\n",i);
		for (int i = 0; i < chtab->n_images; ++i) {
			//printf("i=%d\n",i);
			image_type* current_image = chtab->images[i];
			// Mac images carry their own colours; DOS palette swaps would corrupt them.
			if (current_image != NULL && !is_native_resolution_image(current_image)) {

				int n_colors_to_be_set = n_colors;
				SDL_Palette* current_palette = SDL_GetSurfacePalette(current_image);

				// Fix crashing with the guard graphics of Christmas of Persia.
				if (current_palette != NULL) {
					// one of the guard images (i=25) is only a single transparent pixel
					// this caused SDL_SetPaletteColors to fail, I think because that palette contains only 2 colors
					if (current_palette->ncolors < n_colors_to_be_set) {
						n_colors_to_be_set = current_palette->ncolors;
					}
					if (!SDL_SetPaletteColors(current_palette, scolors, 0, n_colors_to_be_set)) {
						sdlperror("set_chtab_palette: SDL_SetPaletteColors");
						quit(1);
					}
				}
			}
		}
		free(scolors);
	}
}

int has_timer_stopped(int timer_index) {
#ifdef USE_COMPAT_TIMER
	return wait_time[timer_index] == 0;
#else
#ifdef USE_REPLAY
	if ((replaying && skipping_replay) || is_validate_mode) return true;
#endif
	//PSP: overshoot always too big, 333mhz mandatory to read input!
	Uint64 current_counter = SDL_GetPerformanceCounter();
	int ticks_elapsed = (int)((current_counter / perf_counters_per_tick) - (timer_last_counter[timer_index] / perf_counters_per_tick));
	int overshoot = ticks_elapsed - wait_time[timer_index];
	if (overshoot >= 0) {
//		float milliseconds_elapsed = (current_counter - timer_last_counter[timer_index]) * milliseconds_per_counter;
//		printf("timer %d:   frametime (ms) = %5.1f    fps = %.1f    timer ticks elapsed = %d\n", timer_index, milliseconds_elapsed, 1000.0f / milliseconds_elapsed, ticks_elapsed);
		if (overshoot > 0 && overshoot <= 3) {
			current_counter -= overshoot * perf_counters_per_tick;
		}
		timer_last_counter[timer_index] = current_counter;
		return true;
	} else {
		return false;
	}
#endif
}
