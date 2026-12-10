/* Window_Leacted.c - ClassiCube window/input layer for LeactedOS.
 * The game draws into a small framebuffer (LC_FB_W x LC_FB_H); cc_app.c stretches it onto the app window in EV_DRAW.
 * Keys are read with key_held() (PS/2 scancodes), the mouse with the API 3 capture calls. */
#define CC_ALWAYS_FULLSCREEN
#define CC_NO_CURSOR
#include "../_WindowBase.h"
#include "../Platform.h"
#include "../Input.h"
#include "../Event.h"
#include "../String_.h"
#include "../Funcs.h"
#include "../Bitmap.h"
#include "../Errors.h"
#include "../ExtMath.h"
#include "../Options.h"
#include "leact.h"

#ifndef LC_FB_W
#define LC_FB_W 256
#define LC_FB_H 160
#endif
extern const struct leact_api *LC_A;

static struct Bitmap lc_fb;                         /* the picture cc_app.c shows */
const unsigned int* Leacted_Picture(int* w, int* h) { *w = lc_fb.width; *h = lc_fb.height; return (const unsigned int*)lc_fb.scan0; }

/* set by cc_app.c from window events */
static int lc_clicked, lc_mx, lc_my, lc_wantcap, lc_captured, lc_lpend, lc_lhold;
void Leacted_Pointer(int x, int y, int click) {
	lc_mx = x * LC_FB_W / 640; lc_my = y * LC_FB_H / 400;      /* window -> framebuffer pixels (window is 2x) */
	if (click) { lc_lpend = 1; lc_clicked = 1; }
	Pointer_SetPosition(0, lc_mx, lc_my);
}
void Leacted_KeyChar(int ch) { if (ch >= 32 && ch < 127) Event_RaiseInt(&InputEvents.Press, ch); }
int  Leacted_WantCapture(void) { return lc_wantcap && lc_clicked; }
void Leacted_SetCaptured(int on) { lc_captured = on; if (!on) lc_clicked = 0; }

void Window_PreInit(void) { }
void Window_Init(void) {
	DisplayInfo.Width  = LC_FB_W;
	DisplayInfo.Height = LC_FB_H;
	DisplayInfo.ScaleX = 0.5f;
	DisplayInfo.ScaleY = 0.5f;

	Window_Main.Width    = DisplayInfo.Width;
	Window_Main.Height   = DisplayInfo.Height;
	Window_Main.Focused  = true;
	Window_Main.Exists   = true;
	Window_Main.UIScaleX = DEFAULT_UI_SCALE_X;
	Window_Main.UIScaleY = DEFAULT_UI_SCALE_Y;

	DisplayInfo.ContentOffsetX = 0;
	DisplayInfo.ContentOffsetY = 0;
	DisplayInfo.FullRedraw     = true;
}
void Window_Free(void) { }
void Window_Create2D(int width, int height) { (void)width; (void)height; Window_Main.Is3D = false; }
void Window_Create3D(int width, int height) { (void)width; (void)height; Window_Main.Is3D = true; }
void Window_Destroy(void) { }
void Clipboard_GetText(cc_string* value) { (void)value; }
void Clipboard_SetText(const cc_string* value) { (void)value; }
void Window_RequestClose(void) { Event_RaiseVoid(&WindowEvents.Closing); }

/*########################################################################################################################*
*----------------------------------------------------Input processing-----------------------------------------------------*
*#########################################################################################################################*/
static const struct { unsigned short sc; unsigned short key; } lc_keys[] = {
	{ 0x01, CCKEY_ESCAPE }, { 0x0E, CCKEY_BACKSPACE }, { 0x0F, CCKEY_TAB }, { 0x1C, CCKEY_ENTER }, { 0x39, CCKEY_SPACE },
	{ 0x2A, CCKEY_LSHIFT }, { 0x36, CCKEY_RSHIFT }, { 0x1D, CCKEY_LCTRL }, { 0x9D, CCKEY_RCTRL }, { 0x38, CCKEY_LALT }, { 0xB8, CCKEY_RALT },
	{ 0x3A, CCKEY_CAPSLOCK },
	{ 0x80 | 0x48, CCKEY_UP }, { 0x80 | 0x50, CCKEY_DOWN }, { 0x80 | 0x4B, CCKEY_LEFT }, { 0x80 | 0x4D, CCKEY_RIGHT },
	{ 0x80 | 0x47, CCKEY_HOME }, { 0x80 | 0x4F, CCKEY_END }, { 0x80 | 0x49, CCKEY_PAGEUP }, { 0x80 | 0x51, CCKEY_PAGEDOWN },
	{ 0x80 | 0x52, CCKEY_INSERT }, { 0x80 | 0x53, CCKEY_DELETE },
	{ 0x3B, CCKEY_F1 }, { 0x3C, CCKEY_F2 }, { 0x3D, CCKEY_F3 }, { 0x3E, CCKEY_F4 }, { 0x3F, CCKEY_F5 }, { 0x40, CCKEY_F6 },
	{ 0x41, CCKEY_F7 }, { 0x42, CCKEY_F8 }, { 0x43, CCKEY_F9 }, { 0x44, CCKEY_F10 }, { 0x57, CCKEY_F11 }, { 0x58, CCKEY_F12 },
	{ 0x02, CCKEY_1 }, { 0x03, CCKEY_2 }, { 0x04, CCKEY_3 }, { 0x05, CCKEY_4 }, { 0x06, CCKEY_5 }, { 0x07, CCKEY_6 },
	{ 0x08, CCKEY_7 }, { 0x09, CCKEY_8 }, { 0x0A, CCKEY_9 }, { 0x0B, CCKEY_0 },
	{ 0x10, CCKEY_Q }, { 0x11, CCKEY_W }, { 0x12, CCKEY_E }, { 0x13, CCKEY_R }, { 0x14, CCKEY_T }, { 0x15, CCKEY_Y },
	{ 0x16, CCKEY_U }, { 0x17, CCKEY_I }, { 0x18, CCKEY_O }, { 0x19, CCKEY_P },
	{ 0x1E, CCKEY_A }, { 0x1F, CCKEY_S }, { 0x20, CCKEY_D }, { 0x21, CCKEY_F }, { 0x22, CCKEY_G }, { 0x23, CCKEY_H },
	{ 0x24, CCKEY_J }, { 0x25, CCKEY_K }, { 0x26, CCKEY_L },
	{ 0x2C, CCKEY_Z }, { 0x2D, CCKEY_X }, { 0x2E, CCKEY_C }, { 0x2F, CCKEY_V }, { 0x30, CCKEY_B }, { 0x31, CCKEY_N }, { 0x32, CCKEY_M },
	{ 0x29, CCKEY_TILDE }, { 0x0C, CCKEY_MINUS }, { 0x0D, CCKEY_EQUALS }, { 0x1A, CCKEY_LBRACKET }, { 0x1B, CCKEY_RBRACKET },
	{ 0x35, CCKEY_SLASH }, { 0x27, CCKEY_SEMICOLON }, { 0x28, CCKEY_QUOTE }, { 0x33, CCKEY_COMMA }, { 0x34, CCKEY_PERIOD }, { 0x2B, CCKEY_BACKSLASH },
};
static unsigned char lc_keydown[sizeof(lc_keys) / sizeof(lc_keys[0])];

void Window_ProcessEvents(float delta) {
	int i, dx = 0, dy = 0, btn, wheel;
	(void)delta;
	if (!LC_A) return;
	for (i = 0; i < (int)(sizeof(lc_keys) / sizeof(lc_keys[0])); i++) {
		int down = LC_A->key_held(lc_keys[i].sc) ? 1 : 0;
		if (down != lc_keydown[i]) { lc_keydown[i] = (unsigned char)down; Input_Set(lc_keys[i].key, down); }
	}
	LC_A->mouse_rel(&dx, &dy);
	if (dx > 300) dx = 300; else if (dx < -300) dx = -300;      /* a runaway mouse must never send the camera to NaN */
	if (dy > 300) dy = 300; else if (dy < -300) dy = -300;
	wheel = LC_A->mouse_wheel();
	btn   = LC_A->mouse_buttons();
	if (Input.RawMode && lc_captured && (dx || dy)) Event_RaiseRawMove(&PointerEvents.RawMoved, (float)dx, (float)dy);
	if (wheel > 10) wheel = 10; else if (wheel < -10) wheel = -10;
	if (wheel) Mouse_ScrollVWheel((float)wheel);
	/* left button: a click shorter than one frame still counts for one frame */
	if (lc_lpend) { Input_Set(CCMOUSE_L, 1); lc_lhold = 1; lc_lpend = 0; }
	else if (lc_lhold) { if (!(btn & 1)) { Input_Set(CCMOUSE_L, 0); lc_lhold = 0; } }
	else Input_Set(CCMOUSE_L, btn & 1);
	Input_Set(CCMOUSE_R, (btn & 2) ? 1 : 0);
	Input_Set(CCMOUSE_M, (btn & 4) ? 1 : 0);
}

void Cursor_SetPosition(int x, int y) { (void)x; (void)y; }
void Window_EnableRawMouse(void)  { Input.RawMode = true;  lc_wantcap = 1; }
void Window_UpdateRawMouse(void)  { }
void Window_DisableRawMouse(void) { Input.RawMode = false; lc_wantcap = 0; }

/*########################################################################################################################*
*-------------------------------------------------------Gamepads----------------------------------------------------------*
*#########################################################################################################################*/
void Gamepads_PreInit(void) { }
void Gamepads_Init(void)    { }
void Gamepads_Process(float delta) { (void)delta; }

/*########################################################################################################################*
*------------------------------------------------------Framebuffer--------------------------------------------------------*
*#########################################################################################################################*/
void Window_AllocFramebuffer(struct Bitmap* bmp, int width, int height) {
	Platform_Log2("framebuffer %i x %i", &width, &height);
	bmp->scan0  = (BitmapCol*)Mem_Alloc(width * height, 4, "window pixels");
	bmp->width  = width;
	bmp->height = height;
	lc_fb = *bmp;
}
void Window_DrawFramebuffer(Rect2D r, struct Bitmap* bmp) { (void)r; lc_fb = *bmp; }
void Window_FreeFramebuffer(struct Bitmap* bmp) { Mem_Free(bmp->scan0); bmp->scan0 = NULL; lc_fb.scan0 = NULL; }

/*########################################################################################################################*
*------------------------------------------------------Soft keyboard------------------------------------------------------*
*#########################################################################################################################*/
void OnscreenKeyboard_Open(struct OpenKeyboardArgs* args) { (void)args; }
void OnscreenKeyboard_SetText(const cc_string* text) { (void)text; }
void OnscreenKeyboard_Close(void) { }

/*########################################################################################################################*
*-------------------------------------------------------Misc/Other--------------------------------------------------------*
*#########################################################################################################################*/
void Window_ShowDialog(const char* title, const char* msg) { Platform_LogConst(title); Platform_LogConst(msg); }
cc_result Window_OpenFileDialog(const struct OpenFileDialogArgs* args) { (void)args; return ERR_NOT_SUPPORTED; }
cc_result Window_SaveFileDialog(const struct SaveFileDialogArgs* args) { (void)args; return ERR_NOT_SUPPORTED; }
