/* Platform_Leacted.c - ClassiCube platform layer for LeactedOS (freestanding, one app, no threads or network yet).
 * The game is driven one frame per EV_TICK from cc_app.c: Leacted_Setup() once, then Leacted_Frame(). */
#define OVERRIDE_MEM_FUNCTIONS
#define CC_NO_UPDATER
#define CC_NO_DYNLIB
#define CC_NO_SOCKETS
#define CC_NO_THREADING
#define CC_NO_ENCRYPTION
#define CC_NO_OPEN
#define CC_NO_CRASHHANDLER

#include "../Stream.h"
#include "../ExtMath.h"
#include "../Funcs.h"
#include "../Window.h"
#include "../Utils.h"
#include "../Errors.h"
#include "../Options.h"
#include "../PackedCol.h"
#include <stdlib.h>
#include <string.h>
#include "leact.h"
#include "../Launcher.h"
#include "../Game.h"
#include "../Bitmap.h"

const char* Platform_AppNameSuffix  = " LeactedOS";
cc_bool Platform_ReadonlyFilesystem = true;
cc_uint8 Platform_Flags = PLAT_FLAG_SINGLE_PROCESS | PLAT_FLAG_APP_EXIT;
#include "../_PlatformBase.h"

const struct leact_api *LC_A;

/* the launcher is not built; the button widget only wants its button colour */
void LauncherTheme_Load(struct LauncherTheme* t) {
	Mem_Set(t, 0, sizeof(*t));
	t->ButtonForeColor = BitmapColor_RGB(0x60, 0x60, 0x60);
}

/*########################################################################################################################*
*---------------------------------------------------------Memory----------------------------------------------------------*
*#########################################################################################################################*/
/* A first-fit allocator with size headers over one static heap; adjacent free blocks are merged when scanned. */
#ifndef LC_HEAP_SIZE
#define LC_HEAP_SIZE (9 * 1024 * 1024)
#endif
struct lc_blk { cc_uint32 size, used; cc_uint32 pad[2]; };     /* 16 bytes so payloads stay 16-byte aligned */
static cc_uint8 lc_heap[LC_HEAP_SIZE] __attribute__((aligned(16)));
static struct lc_blk* lc_rover;
static cc_bool lc_heap_ready;

static void Heap_Init(void) {
	struct lc_blk* b = (struct lc_blk*)lc_heap;
	b->size = LC_HEAP_SIZE - sizeof(struct lc_blk); b->used = 0;
	lc_rover = b; lc_heap_ready = true;
}
static struct lc_blk* Blk_Next(struct lc_blk* b) {
	cc_uint8* n = (cc_uint8*)b + sizeof(struct lc_blk) + b->size;
	return n >= lc_heap + LC_HEAP_SIZE ? NULL : (struct lc_blk*)n;
}
static void* Heap_Alloc(cc_uint32 size) {
	struct lc_blk *b, *start, *n;
	if (!lc_heap_ready) Heap_Init();
	size = (size + 15) & ~15u;
	start = b = lc_rover;
	for (;;) {
		if (!b->used) {
			while ((n = Blk_Next(b)) && !n->used) b->size += sizeof(struct lc_blk) + n->size;   /* merge */
			if (b->size >= size) {
				if (b->size >= size + sizeof(struct lc_blk) + 16) {                              /* split */
					struct lc_blk* r = (struct lc_blk*)((cc_uint8*)b + sizeof(struct lc_blk) + size);
					r->size = b->size - size - sizeof(struct lc_blk); r->used = 0;
					b->size = size;
				}
				b->used = 1; lc_rover = b;
				return (cc_uint8*)b + sizeof(struct lc_blk);
			}
		}
		n = Blk_Next(b);
		b = n ? n : (struct lc_blk*)lc_heap;
		if (b == start) return NULL;
	}
}
static void Heap_Release(void* p) {
	struct lc_blk* b = (struct lc_blk*)((cc_uint8*)p - sizeof(struct lc_blk));
	b->used = 0;
	if (b < lc_rover) lc_rover = b;
}

void* Mem_TryAlloc(cc_uint32 numElems, cc_uint32 elemsSize) {
	cc_uint32 size = CalcMemSize(numElems, elemsSize);
	return size ? Heap_Alloc(size) : NULL;
}
void* Mem_TryAllocCleared(cc_uint32 numElems, cc_uint32 elemsSize) {
	cc_uint32 size = CalcMemSize(numElems, elemsSize);
	void* ptr = size ? Heap_Alloc(size) : NULL;
	if (ptr) Mem_Set(ptr, 0, size);
	return ptr;
}
void* Mem_TryRealloc(void* mem, cc_uint32 numElems, cc_uint32 elemsSize) {
	cc_uint32 size = CalcMemSize(numElems, elemsSize), old;
	void* ptr;
	if (!size) return NULL;
	if (!mem) return Heap_Alloc(size);
	old = ((struct lc_blk*)((cc_uint8*)mem - sizeof(struct lc_blk)))->size;
	if (size <= old) return mem;
	ptr = Heap_Alloc(size);
	if (!ptr) return NULL;
	Mem_Copy(ptr, mem, old);
	Heap_Release(mem);
	return ptr;
}
void Mem_Free(void* mem) { if (mem) Heap_Release(mem); }

/*########################################################################################################################*
*------------------------------------------------------Logging/Time-------------------------------------------------------*
*#########################################################################################################################*/
void Platform_Log(const char* msg, int len) {
	char buf[200];
	if (len > 199) len = 199;
	Mem_Copy(buf, msg, len); buf[len] = 0;
	if (LC_A) LC_A->log(buf);
}
TimeMS DateTime_CurrentUTC(void) { return 0; }
void DateTime_CurrentLocal(struct cc_datetime* t) { Mem_Set(t, 0, sizeof(struct cc_datetime)); }

/*########################################################################################################################*
*--------------------------------------------------------Stopwatch--------------------------------------------------------*
*#########################################################################################################################*/
cc_uint64 Stopwatch_Measure(void) { return LC_A ? (cc_uint64)LC_A->ticks() : 0; }     /* 100 per second */
cc_uint64 Stopwatch_ElapsedMicroseconds(cc_uint64 beg, cc_uint64 end) {
	if (end < beg) return 0;
	return (end - beg) * 10000;
}

/*########################################################################################################################*
*--------------------------------------------------------Threading--------------------------------------------------------*
*#########################################################################################################################*/
void Thread_Sleep(cc_uint32 milliseconds) { (void)milliseconds; }


/*########################################################################################################################*
*-----------------------------------------------------Directory/File------------------------------------------------------*
*#########################################################################################################################*/
const cc_result ReturnCode_FileShareViolation = 1000000000;
const cc_result ReturnCode_FileNotFound     = -1;
const cc_result ReturnCode_PathNotFound     = -2;
const cc_result ReturnCode_DirectoryExists  = -3;

#define LC_FILE_COUNT 8
#define LC_FILE_MAX   (3u << 20)
struct lc_file {
	cc_bool used, writable;
	cc_uint32 pos, len, cap;
	cc_uint8* data;
	char path[FILENAME_SIZE];
};
static struct lc_file lc_files[LC_FILE_COUNT];

static int LC_FileHandle(cc_file h) {
	return h > 0 && h <= LC_FILE_COUNT && lc_files[h - 1].used ? h - 1 : -1;
}
static int LC_EncodePath(char* dst, cc_uint32 max, const cc_string* path) {
	static const char prefix[] = "CLASSIC/";
	cc_uint32 out = 0;
	if (!path || path->length + sizeof(prefix) > max) return 0;
	for (cc_uint32 i = 0; i < sizeof(prefix) - 1; i++) dst[out++] = prefix[i];
	for (cc_uint32 i = 0; i < path->length; i++) {
		char c = path->buffer[i];
		if (!c || c == ':' || c < 32) return 0;
		dst[out++] = (c == '\\') ? '/' : c;
	}
	dst[out] = '\0';
	return out != sizeof(prefix) - 1;
}
static int LC_FilePath(const cc_filepath* path, char* out, cc_uint32 max) {
	cc_string raw;
	if (!path) return 0;
	static const char prefix[] = "CLASSIC/";
	for (int i = 0; i < 8; i++) if (path->buffer[i] != prefix[i]) return 0;
	String_InitArray(raw, (char*)path->buffer);
	raw.length = String_Length(path->buffer);
	if ((cc_uint32)raw.length >= max) return 0;
	String_CopyToRaw(out, max - 1, &raw);
	out[raw.length] = '\0';
	return 1;
}
static int LC_NewFile(const char* path, int writable, cc_uint32 len) {
	int i;
	if (!LC_A || len > LC_FILE_MAX) return -1;
	for (i = 0; i < LC_FILE_COUNT && lc_files[i].used; i++) { }
	if (i == LC_FILE_COUNT) return -1;
	struct lc_file* f = &lc_files[i];
	Mem_Set(f, 0, sizeof(*f));
	f->used = true; f->writable = writable; f->len = len; f->cap = len;
	String_CopyToRaw(f->path, sizeof(f->path), &(cc_string){ (char*)path, String_Length(path) });
	if (len) {
		f->data = Heap_Alloc(len);
		if (!f->data) { Mem_Set(f, 0, sizeof(*f)); return -1; }
	}
	return i + 1;
}
static int LC_LoadWriteFile(struct lc_file* f) {
	cc_uint32 size = 0; int isDir = 0;
	int res = LC_A->storage_info(f->path, &size, &isDir);
	if (res) return 0;
	if (isDir || size > LC_FILE_MAX) return -2;
	f->len = f->cap = size;
	if (!size) return 1;
	f->data = Heap_Alloc(size);
	if (!f->data) return -1;
	int got = LC_A->storage_read(f->path, 0, f->data, size);
	if (got != (int)size) { Heap_Release(f->data); f->data = NULL; return -2; }
	return 1;
}

void Platform_EncodePath(cc_filepath* dst, const cc_string* path) {
	if (!dst || !LC_EncodePath(dst->buffer, sizeof(dst->buffer), path)) dst->buffer[0] = '\0';
}
void Platform_DecodePath(cc_string* dst, const cc_filepath* path) {
	const char* src = path->buffer;
	static const char prefix[] = "CLASSIC/";
	int match = 1;
	for (int i = 0; i < 8; i++) if (src[i] != prefix[i]) match = 0;
	if (match) src += 8;
	String_AppendConst(dst, src);
}
void Directory_GetCachePath(cc_string* path) { (void)path; }
cc_result Directory_Create2(const cc_filepath* path) {
	char p[FILENAME_SIZE]; cc_uint32 size; int isDir;
	if (!LC_FilePath(path, p, sizeof(p))) return ERR_INVALID_ARGUMENT;
	if (!LC_A) return ReturnCode_PathNotFound;
	if (LC_A->storage_info(p, &size, &isDir) == 0) return isDir ? ReturnCode_DirectoryExists : ReturnCode_PathNotFound;
	return LC_A->storage_mkdir(p) ? ReturnCode_PathNotFound : 0;
}
int File_Exists(const cc_filepath* path) {
	char p[FILENAME_SIZE]; cc_uint32 size; int isDir;
	return LC_FilePath(path, p, sizeof(p)) && LC_A && !LC_A->storage_info(p, &size, &isDir) && !isDir;
}
cc_result Directory_Enum(const cc_string* dirPath, void* obj, Directory_EnumCallback callback) {
	char path[FILENAME_SIZE], name[44], entryBuffer[FILENAME_SIZE];
	cc_string entry; int isDir;
	if (!LC_A || !callback || !LC_EncodePath(path, sizeof(path), dirPath)) return ERR_INVALID_ARGUMENT;
	for (cc_uint32 i = 0;; i++) {
		int res = LC_A->storage_list(path, i, name, sizeof(name), &isDir);
		if (res < 0) return ReturnCode_PathNotFound;
		if (!res) return 0;
		String_InitArray(entry, entryBuffer);
		String_Copy(&entry, dirPath);
		if (entry.length && entry.buffer[entry.length - 1] != '/' && entry.buffer[entry.length - 1] != '\\') String_Append(&entry, '/');
		String_AppendConst(&entry, name);
		callback(&entry, obj, isDir);
	}
}
cc_result File_Open(cc_file* file, const cc_filepath* path) {
	char p[FILENAME_SIZE]; cc_uint32 size; int isDir;
	if (!file || !LC_FilePath(path, p, sizeof(p))) return ERR_INVALID_ARGUMENT;
	if (!LC_A || LC_A->storage_info(p, &size, &isDir) || isDir) return ReturnCode_FileNotFound;
	int h = LC_NewFile(p, false, 0);
	if (h < 0) return ERR_OUT_OF_MEMORY;
	lc_files[h - 1].len = size; *file = h;
	return 0;
}
cc_result File_Create(cc_file* file, const cc_filepath* path) {
	char p[FILENAME_SIZE];
	if (!file || !LC_FilePath(path, p, sizeof(p))) return ERR_INVALID_ARGUMENT;
	int h = LC_NewFile(p, true, 0);
	if (h < 0) return ERR_OUT_OF_MEMORY;
	*file = h; return 0;
}
cc_result File_OpenOrCreate(cc_file* file, const cc_filepath* path) {
	char p[FILENAME_SIZE];
	if (!file || !LC_FilePath(path, p, sizeof(p)) || !LC_A) return ERR_INVALID_ARGUMENT;
	int h = LC_NewFile(p, true, 0);
	if (h < 0) return ERR_OUT_OF_MEMORY;
	struct lc_file* f = &lc_files[h - 1];
	int res = LC_LoadWriteFile(f);
	if (res < 0) {
		Heap_Release(f->data); Mem_Set(f, 0, sizeof(*f));
		return res == -1 ? ERR_OUT_OF_MEMORY : ReturnCode_PathNotFound;
	}
	*file = h; return 0;
}
cc_result File_Read(cc_file file, void* data, cc_uint32 count, cc_uint32* bytesRead) {
	int h = LC_FileHandle(file);
	if (h < 0 || !bytesRead || (count && !data)) return ERR_INVALID_ARGUMENT;
	struct lc_file* f = &lc_files[h];
	*bytesRead = 0;
	if (f->pos >= f->len || !count) return 0;
	if (count > f->len - f->pos) count = f->len - f->pos;
	if (f->writable) { Mem_Copy(data, f->data + f->pos, count); *bytesRead = count; }
	else {
		int n = LC_A->storage_read(f->path, f->pos, data, count);
		if (n < 0) return ERR_INVALID_ARGUMENT;
		*bytesRead = (cc_uint32)n;
	}
	f->pos += *bytesRead;
	return 0;
}
cc_result File_Write(cc_file file, const void* data, cc_uint32 count, cc_uint32* bytesWrote) {
	int h = LC_FileHandle(file);
	if (h < 0 || !bytesWrote || (count && !data)) return ERR_INVALID_ARGUMENT;
	struct lc_file* f = &lc_files[h];
	*bytesWrote = 0;
	if (!f->writable || count > LC_FILE_MAX - f->pos) return ERR_INVALID_ARGUMENT;
	if (!count) return 0;
	cc_uint32 end = f->pos + count;
	if (end > f->cap) {
		cc_uint32 cap = end;
		cc_uint8* next = Heap_Alloc(cap);
		if (!next) return ERR_OUT_OF_MEMORY;
		if (f->len) Mem_Copy(next, f->data, f->len);
		Heap_Release(f->data); f->data = next; f->cap = cap;
	}
	if (f->pos > f->len) Mem_Set(f->data + f->len, 0, f->pos - f->len);
	if (count) Mem_Copy(f->data + f->pos, data, count);
	f->pos = end; if (end > f->len) f->len = end;
	*bytesWrote = count;
	return 0;
}
cc_result File_Close(cc_file file) {
	int h = LC_FileHandle(file);
	if (h < 0) return ERR_INVALID_ARGUMENT;
	struct lc_file* f = &lc_files[h];
	int res = f->writable && LC_A->storage_write(f->path, f->data, f->len) ? ERR_INVALID_ARGUMENT : 0;
	Heap_Release(f->data); Mem_Set(f, 0, sizeof(*f));
	return res;
}
cc_result File_Seek(cc_file file, int offset, int seekType) {
	int h = LC_FileHandle(file);
	if (h < 0 || seekType < FILE_SEEKFROM_BEGIN || seekType > FILE_SEEKFROM_END) return ERR_INVALID_ARGUMENT;
	struct lc_file* f = &lc_files[h];
	cc_uint32 base = seekType == FILE_SEEKFROM_BEGIN ? 0 : seekType == FILE_SEEKFROM_CURRENT ? f->pos : f->len;
	if (offset == (-2147483647 - 1) || (offset < 0 && (cc_uint32)(-offset) > base) ||
		(offset > 0 && (cc_uint32)offset > LC_FILE_MAX - base)) return ERR_INVALID_ARGUMENT;
	f->pos = offset < 0 ? base - (cc_uint32)(-offset) : base + (cc_uint32)offset;
	return 0;
}
cc_result File_Position(cc_file file, cc_uint32* pos) {
	int h = LC_FileHandle(file); if (h < 0 || !pos) return ERR_INVALID_ARGUMENT;
	*pos = lc_files[h].pos; return 0;
}
cc_result File_Length(cc_file file, cc_uint32* len) {
	int h = LC_FileHandle(file); if (h < 0 || !len) return ERR_INVALID_ARGUMENT;
	*len = lc_files[h].len; return 0;
}

/*########################################################################################################################*
*--------------------------------------------------------Platform---------------------------------------------------------*
*#########################################################################################################################*/
void Platform_Init(void) { if (!lc_heap_ready) Heap_Init(); }
void Platform_Free(void) { for (int i = 0; i < LC_FILE_COUNT; i++) if (lc_files[i].used) File_Close(i + 1); }
cc_bool Platform_DescribeError(cc_result res, cc_string* dst) { (void)res; (void)dst; return false; }

cc_result Process_StartGame2(const cc_string* args, int numArgs) { (void)args; (void)numArgs; return 0; }
int Platform_GetCommandLineArgs(int argc, STRING_REF char** argv, cc_string* args) { (void)argc; (void)argv; (void)args; return 0; }
cc_result Platform_SetDefaultCurrentDirectory(void) {
	Platform_ReadonlyFilesystem = !LC_A || !LC_A->storage_mkdir || LC_A->storage_mkdir("CLASSIC") != 0;
	return Platform_ReadonlyFilesystem ? ReturnCode_PathNotFound : 0;
}
void Process_Exit(cc_result code) { (void)code; if (LC_A) LC_A->close(); }

/*########################################################################################################################*
*-----------------------------------------------------Entry from the app--------------------------------------------------*
*#########################################################################################################################*/
#include "../main_impl.h"

static int lc_game_up;
int Leacted_Setup(const struct leact_api* api) {
	LC_A = api;
	SetupProgram(0, NULL);
	Options_Get(LOPT_USERNAME, &Game_Username, DEFAULT_USERNAME);   /* singleplayer */
	Game_Setup();
	lc_game_up = 1;
	return 0;
}
/* one frame; returns non-zero when the game wants to quit */
int Leacted_Frame(void) {
	if (!lc_game_up) return 1;
	if (Game_Running && Window_Main.Exists) { Game_RenderFrame(); return 0; }
	lc_game_up = 0;
	Game_Free();
	Window_Destroy();
	return 1;
}
