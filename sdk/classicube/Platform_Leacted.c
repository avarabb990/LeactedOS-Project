/* Platform_Leacted.c - ClassiCube platform layer for LeactedOS (freestanding, one app, no threads, no files, no network yet).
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
/* There is no writable disk for the game yet: every file operation fails, but making a folder "succeeds". */
const cc_result ReturnCode_FileShareViolation = 1000000000;
const cc_result ReturnCode_FileNotFound     = -1;
const cc_result ReturnCode_PathNotFound     = -1;
const cc_result ReturnCode_DirectoryExists  = -2;

void Platform_EncodePath(cc_filepath* dst, const cc_string* path) {
	int len = String_CopyToRaw(dst->buffer, sizeof(dst->buffer) - 1, path);
	dst->buffer[len] = '\0';
}
void Platform_DecodePath(cc_string* dst, const cc_filepath* path) { String_AppendConst(dst, path->buffer); }
void Directory_GetCachePath(cc_string* path) { (void)path; }
cc_result Directory_Create2(const cc_filepath* path) { (void)path; return 0; }
int File_Exists(const cc_filepath* path) { (void)path; return false; }
cc_result Directory_Enum(const cc_string* dirPath, void* obj, Directory_EnumCallback callback) { (void)dirPath; (void)obj; (void)callback; return ERR_NOT_SUPPORTED; }
cc_result File_Open(cc_file* file, const cc_filepath* path) { (void)file; (void)path; return ERR_NOT_SUPPORTED; }
cc_result File_Create(cc_file* file, const cc_filepath* path) { (void)file; (void)path; return ERR_NOT_SUPPORTED; }
cc_result File_OpenOrCreate(cc_file* file, const cc_filepath* path) { (void)file; (void)path; return ERR_NOT_SUPPORTED; }
cc_result File_Read(cc_file file, void* data, cc_uint32 count, cc_uint32* bytesRead) { (void)file; (void)data; (void)count; (void)bytesRead; return ERR_NOT_SUPPORTED; }
cc_result File_Write(cc_file file, const void* data, cc_uint32 count, cc_uint32* bytesWrote) { (void)file; (void)data; (void)count; (void)bytesWrote; return ERR_NOT_SUPPORTED; }
cc_result File_Close(cc_file file) { (void)file; return ERR_NOT_SUPPORTED; }
cc_result File_Seek(cc_file file, int offset, int seekType) { (void)file; (void)offset; (void)seekType; return ERR_NOT_SUPPORTED; }
cc_result File_Position(cc_file file, cc_uint32* pos) { (void)file; (void)pos; return ERR_NOT_SUPPORTED; }
cc_result File_Length(cc_file file, cc_uint32* len) { (void)file; (void)len; return ERR_NOT_SUPPORTED; }

/*########################################################################################################################*
*--------------------------------------------------------Platform---------------------------------------------------------*
*#########################################################################################################################*/
void Platform_Init(void) { if (!lc_heap_ready) Heap_Init(); }
void Platform_Free(void) { }
cc_bool Platform_DescribeError(cc_result res, cc_string* dst) { (void)res; (void)dst; return false; }

cc_result Process_StartGame2(const cc_string* args, int numArgs) { (void)args; (void)numArgs; return 0; }
int Platform_GetCommandLineArgs(int argc, STRING_REF char** argv, cc_string* args) { (void)argc; (void)argv; (void)args; return 0; }
cc_result Platform_SetDefaultCurrentDirectory(void) { return 0; }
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
