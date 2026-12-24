///////////////////////////////////////////////////////////////////////////////
// fbx2mdl window - turns FBX characters and animations into GameStudio models.
//
// Open this file in SED and press Run. fbx2mdl.exe must be in the same folder:
// it does the converting, this script is the window around it.
//
// How it works:
//   1. main() puts normal Windows buttons, lists and text boxes on the engine's
//      own window, and keeps a rectangle of it free for the 3D view.
//   2. window_message() is called by Windows for every click and dropped file.
//   3. convert_model() runs fbx2mdl.exe, shows what it said, and loads the model.
//
// zlib licence: use it for anything, change it, share it.
// Jason Dube, nitroengine.dev
///////////////////////////////////////////////////////////////////////////////
#include <acknex.h>
#include <windows.h>
#include <stdio.h>

// a few Windows functions and structures that lite-C's windows.h leaves out
long WINAPI DragQueryFile(long drop, long number, char* path, long size);
long WINAPI DragFinish(long drop);
long WINAPI DragAcceptFiles(long window, long yes);
typedef struct STARTUPINFO {
	long cb; char* lpReserved; char* lpDesktop; char* lpTitle;
	long dwX; long dwY; long dwXSize; long dwYSize; long dwXCountChars; long dwYCountChars; long dwFillAttribute;
	long dwFlags; short wShowWindow; short cbReserved2; long lpReserved2;
	long hStdInput; long hStdOutput; long hStdError;
} STARTUPINFO;
typedef struct PROCESS_INFORMATION { long hProcess; long hThread; long dwProcessId; long dwThreadId; } PROCESS_INFORMATION;
typedef struct SECURITY_ATTRIBUTES { long nLength; long lpSecurityDescriptor; long bInheritHandle; } SECURITY_ATTRIBUTES;
#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL 0x20A
#endif

// ------------------------------------------------------------ sizes, in pixels
#define WIN_W 1000
#define WIN_H 640
#define VIEW_X 352          // the 3D view
#define VIEW_Y 12
#define VIEW_W 636
#define VIEW_H 440

// ------------------------------------------- a number for each button and list
#define ID_MODEL_BROWSE 101
#define ID_ANIM_LIST    102
#define ID_ANIM_ADD     103
#define ID_ANIM_REMOVE  104
#define ID_ANIM_NAME    105
#define ID_BAKED        106
#define ID_BONES        107
#define ID_SAVE_BROWSE  108
#define ID_CONVERT      109
#define ID_PLAY_LIST    110
#define ID_PREVIOUS     111
#define ID_NEXT         112

HWND box_model, box_anims, box_name, box_baked, box_bones, box_scale, box_save, box_convert, box_play, box_playing, box_messages;

// --------------------------------------------------------------- what you chose
#define MAX_ANIMS 60
#define PATH_LEN  260
char model_file[260];
char save_file[260];
char anim_file[15600];      // MAX_ANIMS file names, PATH_LEN letters each
char anim_name[960];        // MAX_ANIMS names, 16 letters each
int anim_count = 0;

char* file_of(int i) { return anim_file + i * PATH_LEN; }
char* name_of(int i) { return anim_name + i * 16; }

// --------------------------------------------------------- the model in the view
ENTITY* model = NULL;
char play_name[32];         // the animation that is playing
var view_turn = 200;        // the camera: turned around the model, looking down, distance
var view_tilt = -12;
var view_dist = 200;
var floor_move = 0;         // how far the floor has slid under a walking model
int dragging = 0; int drag_x; int drag_y;

int want_convert = 0;       // set by the Convert button, done by main()
char text[24000];           // for putting longer texts together
char command[24000];

///////////////////////////////////////////////////////////////////////////////
// Small helpers for text
///////////////////////////////////////////////////////////////////////////////

// "C:\models\Walking.fbx" -> "Walking.fbx"
char* without_folder(char* path)
{
	int i; int start = 0;
	for (i = 0; path[i]; i++) if (path[i] == '\\' || path[i] == '/') start = i + 1;
	return path + start;
}

// finds a word in a text; returns its position or -1
int find_text(char* where, char* word, int from)
{
	int i; int k;
	for (i = from; where[i]; i++) {
		k = 0;
		while (word[k] && where[i + k] == word[k]) k++;
		if (!word[k]) return i;
	}
	return -1;
}

// keeps only the letters, in lowercase, 10 at most: "Walking(2).fbx" -> "walking"
void make_anim_name(char* from, char* to)
{
	int i; int n = 0; int c;
	for (i = 0; from[i] && from[i] != '.' && n < 10; i++) {
		c = from[i];
		if (c >= 'A' && c <= 'Z') c += 32;
		if (c >= 'a' && c <= 'z') { to[n] = c; n++; }
	}
	to[n] = 0;
	if (n == 0) strcpy(to, "anim");
}

// is it an .fbx file?
int is_fbx(char* path)
{
	int n = strlen(path);
	if (n < 5) return 0;
	return path[n-4] == '.' && (path[n-3] == 'f' || path[n-3] == 'F') && (path[n-2] == 'b' || path[n-2] == 'B') && (path[n-1] == 'x' || path[n-1] == 'X');
}

void say(char* message) { SetWindowText(box_messages, message); }

///////////////////////////////////////////////////////////////////////////////
// The character and the list of animations
///////////////////////////////////////////////////////////////////////////////

void set_model(char* path)
{
	strcpy(model_file, path);
	SetWindowText(box_model, without_folder(model_file));
	strcpy(save_file, path);                        // save next to it: hero.fbx -> hero.mdl
	strcpy(save_file + strlen(save_file) - 4, ".mdl");
	SetWindowText(box_save, save_file);
	say("Add animations if you have them, then press Convert.");
}

// one line of the list: "walking   (Walking.fbx)"
void show_anim(int i, int is_new)
{
	strcpy(text, name_of(i)); strcat(text, "   ("); strcat(text, without_folder(file_of(i))); strcat(text, ")");
	if (!is_new) SendMessage(box_anims, LB_DELETESTRING, i, 0);
	SendMessage(box_anims, LB_INSERTSTRING, i, text);
}

void select_anim(int i)
{
	SendMessage(box_anims, LB_SETCURSEL, i, 0);
	if (i >= 0) SetWindowText(box_name, name_of(i)); else SetWindowText(box_name, "");
}

void add_anim(char* path)
{
	if (anim_count >= MAX_ANIMS) return;
	strcpy(file_of(anim_count), path);
	make_anim_name(without_folder(path), name_of(anim_count));
	show_anim(anim_count, 1);
	anim_count++;
	select_anim(anim_count - 1);
}

void remove_anim(int i)
{
	int k;
	if (i < 0 || i >= anim_count) return;
	for (k = i; k < anim_count - 1; k++) { strcpy(file_of(k), file_of(k + 1)); strcpy(name_of(k), name_of(k + 1)); }
	anim_count--;
	SendMessage(box_anims, LB_DELETESTRING, i, 0);
	if (i >= anim_count) i = anim_count - 1;
	select_anim(i);
}

// a dropped file: the first one is the character, the others are animations
void add_file(char* path)
{
	if (!is_fbx(path)) { say("That isn't an FBX file."); return; }
	if (strlen(path) >= PATH_LEN) { say("That file's folder name is too long."); return; }
	if (!model_file[0]) set_model(path); else add_anim(path);
}

///////////////////////////////////////////////////////////////////////////////
// The Windows "Open" and "Save" boxes
///////////////////////////////////////////////////////////////////////////////
char picked[8000];

void ask_for_files(int for_model)
{
	OPENFILENAME box; char path[600]; int i;
	memset(&box, 0, sizeof(OPENFILENAME)); picked[0] = 0; picked[1] = 0;
	box.lStructSize = sizeof(OPENFILENAME);
	box.hwndOwner = hWnd;
	box.lpstrFilter = "FBX files\0*.fbx\0\0";
	box.lpstrFile = picked;
	box.nMaxFile = 7990;
	box.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
	if (for_model) box.lpstrTitle = "Choose the character";
	else { box.lpstrTitle = "Choose animations (you can pick several)"; box.Flags |= OFN_ALLOWMULTISELECT; }
	if (!GetOpenFileName(&box)) return;

	if (for_model) { if (is_fbx(picked)) set_model(picked); return; }
	i = strlen(picked) + 1;
	if (!picked[i]) { add_anim(picked); return; }      // one file: its full name
	while (picked[i]) {                                // several: the folder, then each name
		strcpy(path, picked); strcat(path, "\\"); strcat(path, picked + i);
		if (is_fbx(path) && strlen(path) < PATH_LEN) add_anim(path);
		i += strlen(picked + i) + 1;
	}
}

void ask_where_to_save()
{
	OPENFILENAME box; char path[260];
	GetWindowText(box_save, path, 259);
	memset(&box, 0, sizeof(OPENFILENAME));
	box.lStructSize = sizeof(OPENFILENAME);
	box.hwndOwner = hWnd;
	box.lpstrFilter = "GameStudio models\0*.mdl\0\0";
	box.lpstrFile = path;
	box.nMaxFile = 259;
	box.lpstrDefExt = "mdl";
	box.lpstrTitle = "Save the model as";
	box.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;
	if (GetSaveFileName(&box)) SetWindowText(box_save, path);
}

///////////////////////////////////////////////////////////////////////////////
// Showing the finished model
///////////////////////////////////////////////////////////////////////////////

// plays animation number i of the model (0 = the first), and shows its name under the picture
void play(int i)
{
	char label[80]; int count = SendMessage(box_play, LB_GETCOUNT, 0, 0);
	if (count == 0) { SetWindowText(box_playing, "This model has no animations"); return; }
	if (i < 0) i = count - 1;                          // before the first comes the last, and the other way round
	if (i >= count) i = 0;
	SendMessage(box_play, LB_SETCURSEL, i, 0);
	SendMessage(box_play, LB_GETTEXT, i, play_name);
	sprintf(label, "%s  (%d of %d)", play_name, i + 1, count);
	SetWindowText(box_playing, label);
	if (model) model.skill1 = 0;                       // from its beginning
}

// fbx2mdl ends with a line such as  "... - idle(23), walk(16), 40 x 70 x 72 quants"
// every  name(number)  in it is an animation in the model
void read_anim_names(char* said)
{
	int i = find_text(said, " frames - ", 0); int n; int start; char name[32];
	SendMessage(box_play, LB_RESETCONTENT, 0, 0);
	play_name[0] = 0;
	if (i < 0) return;
	i += 10;
	while (said[i] && said[i] != '\n') {
		while (said[i] == ' ' || said[i] == ',') i++;
		start = i; n = 0;
		while (said[i] >= 'a' && said[i] <= 'z' && n < 31) { name[n] = said[i]; n++; i++; }
		name[n] = 0;
		if (n == 0 || said[i] != '(') return;           // the size comes next: no more names
		while (said[i] && said[i] != ')') i++;
		i++;
		SendMessage(box_play, LB_ADDSTRING, 0, name);
	}
}

// the engine keeps a model in memory by its file name, so each new one is loaded from a fresh copy
int copy_number = 0;
void show_model(char* path)
{
	char copy[300]; char number[16];
	GetTempPath(250, copy);
	copy_number++;
	sprintf(number, "%d", copy_number);
	strcat(copy, "fbx2mdl_view"); strcat(copy, number); strcat(copy, ".mdl");
	if (model) { ent_remove(model); model = NULL; }
	if (!CopyFile(path, copy, 0)) return;
	model = ent_create(copy, nullvector, NULL);
	DeleteFile(copy);
	if (!model) return;
	set(model, PASSABLE);
	c_setminmax(model);
	model.z = -model.min_z;                            // feet on the floor
	view_dist = 2.4 * maxv(model.max_z - model.min_z, maxv(model.max_x - model.min_x, model.max_y - model.min_y));
	floor_move = 0;
	play(0);
}

// the walking speed that fbx2mdl measured, in quants per second (0 = it doesn't walk)
char messages[8000];
var walking_speed()
{
	char line[64]; int i; int k;
	if (!play_name[0]) return 0;
	strcpy(line, play_name); strcat(line, " walks in place");
	i = find_text(messages, line, 0);
	if (i < 0) return 0;
	i = find_text(messages, "move the model ", i);
	if (i < 0) return 0;
	i += 15; k = 0;
	while (messages[i] >= '0' && messages[i] <= '9') { k = k * 10 + messages[i] - '0'; i++; }
	return k;
}

// how long the animation takes: fbx2mdl stores 15 frames per second, and says "walk(16)" for 16 frames
var play_seconds()
{
	char word[64]; int i; int k = 0;
	strcpy(word, play_name); strcat(word, "(");
	i = find_text(messages, word, 0);
	if (i < 0) return 1;
	i += strlen(word);
	while (messages[i] >= '0' && messages[i] <= '9') { k = k * 10 + messages[i] - '0'; i++; }
	if (k < 1) k = 1;
	return k / 15.0;
}

// lines on the floor, one square = 16 quants
void draw_floor()
{
	var i; var shift = cycle(floor_move, 0, 16);
	for (i = -160; i <= 160; i += 16) {
		draw_line3d(vector(i - shift, -160, 0), NULL, 100);
		draw_line3d(vector(i - shift, 160, 0), vector(110, 100, 90), 100);
		draw_line3d(vector(-160, i, 0), NULL, 100);
		draw_line3d(vector(160, i, 0), vector(110, 100, 90), 100);
	}
}

///////////////////////////////////////////////////////////////////////////////
// Running fbx2mdl.exe
///////////////////////////////////////////////////////////////////////////////

void add_quoted(char* what)
{
	if (command[0]) strcat(command, " ");
	strcat(command, "\""); strcat(command, what); strcat(command, "\"");
}

void convert_model()
{
	STARTUPINFO start; PROCESS_INFORMATION process; SECURITY_ATTRIBUTES share;
	HANDLE log; char file[300]; char scale[32]; long result; long length; int i;

	if (!model_file[0]) { say("Choose a character first."); return; }
	GetWindowText(box_save, save_file, 259);
	GetWindowText(box_scale, scale, 31);
	for (i = 0; scale[i]; i++) if (scale[i] == ',') scale[i] = '.';   // 0,5 means 0.5
	if (str_to_num(_str(scale)) <= 0) { say("The size must be a number above 0, such as 1 or 0.5."); return; }

	// the same command you would type yourself
	GetCurrentDirectory(299, file);                 // the folder of this script
	strcat(file, "\\fbx2mdl.exe");
	command[0] = 0; add_quoted(file);
	add_quoted(model_file);
	for (i = 0; i < anim_count; i++) {
		strcpy(text, file_of(i)); strcat(text, ":"); strcat(text, name_of(i));
		add_quoted(text);
	}
	strcat(command, " -o"); add_quoted(save_file);
	strcat(command, " --scale"); add_quoted(scale);
	if (SendMessage(box_bones, BM_GETCHECK, 0, 0)) strcat(command, " --bones");

	// everything it says goes into a text file, which we read afterwards
	GetTempPath(250, file); strcat(file, "fbx2mdl_messages.txt");
	memset(&share, 0, sizeof(SECURITY_ATTRIBUTES)); share.nLength = sizeof(SECURITY_ATTRIBUTES); share.bInheritHandle = 1;
	log = CreateFile(file, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &share, CREATE_ALWAYS, 0, 0);
	memset(&start, 0, sizeof(STARTUPINFO)); start.cb = sizeof(STARTUPINFO);
	start.dwFlags = STARTF_USESTDHANDLES; start.hStdOutput = log; start.hStdError = log;
	memset(&process, 0, sizeof(PROCESS_INFORMATION));

	say("Converting...");
	EnableWindow(box_convert, 0);
	result = CreateProcess(NULL, command, NULL, NULL, 1, CREATE_NO_WINDOW, NULL, NULL, &start, &process);
	CloseHandle(log);
	if (!result) {
		say("fbx2mdl.exe wasn't found. It must be in the same folder as this script.");
		EnableWindow(box_convert, 1);
		return;
	}
	while (WaitForSingleObject(process.hProcess, 0) != 0) wait(1);   // the window stays alive meanwhile
	GetExitCodeProcess(process.hProcess, &result);
	CloseHandle(process.hThread); CloseHandle(process.hProcess);

	// show what it said
	log = CreateFile(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, 0);
	length = 0; ReadFile(log, messages, 7900, &length, NULL); messages[length] = 0;
	CloseHandle(log); DeleteFile(file);
	if (result == 0) { strcpy(text, "Done. "); strcat(text, messages); } else { strcpy(text, "It didn't work.\r\n"); strcat(text, messages); }
	say(text);
	EnableWindow(box_convert, 1);
	if (result == 0) { read_anim_names(messages); show_model(save_file); }
}

///////////////////////////////////////////////////////////////////////////////
// Clicks, dropped files and the mouse in the 3D view
///////////////////////////////////////////////////////////////////////////////
LRESULT CALLBACK engine_message(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

void button_pressed(int id, int what)
{
	int i;
	if (id == ID_MODEL_BROWSE) ask_for_files(1);
	if (id == ID_ANIM_ADD) ask_for_files(0);
	if (id == ID_ANIM_REMOVE) remove_anim(SendMessage(box_anims, LB_GETCURSEL, 0, 0));
	if (id == ID_ANIM_LIST && what == LBN_SELCHANGE) select_anim(SendMessage(box_anims, LB_GETCURSEL, 0, 0));
	if (id == ID_ANIM_NAME && what == EN_KILLFOCUS) {   // finished typing a name
		i = SendMessage(box_anims, LB_GETCURSEL, 0, 0);
		if (i >= 0) { GetWindowText(box_name, text, 100); make_anim_name(text, name_of(i)); show_anim(i, 0); select_anim(i); }
	}
	if (id == ID_SAVE_BROWSE) ask_where_to_save();
	if (id == ID_CONVERT) want_convert = 1;
	if (id == ID_PREVIOUS && model) play(SendMessage(box_play, LB_GETCURSEL, 0, 0) - 1);
	if (id == ID_NEXT && model) play(SendMessage(box_play, LB_GETCURSEL, 0, 0) + 1);
	if (id == ID_PLAY_LIST && what == LBN_SELCHANGE) play(SendMessage(box_play, LB_GETCURSEL, 0, 0));
}

LRESULT CALLBACK window_message(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	int x; int y; int i; int n; char path[600];
	if (message == WM_COMMAND) { button_pressed(wParam & 0xffff, (wParam >> 16) & 0xffff); return 0; }
	if (message == WM_DROPFILES) {
		n = DragQueryFile(wParam, -1, NULL, 0);
		for (i = 0; i < n; i++) { DragQueryFile(wParam, i, path, 599); add_file(path); }
		DragFinish(wParam);
		return 0;
	}
	// Windows' own colours for the labels, and its own mouse pointer
	if (message == WM_CTLCOLORSTATIC || message == WM_SETCURSOR) return DefWindowProc(window, message, wParam, lParam);
	x = lParam & 0xffff; y = (lParam >> 16) & 0xffff;
	if (message == WM_LBUTTONDOWN) { SetFocus(window); SetCapture(window); dragging = 1; drag_x = x; drag_y = y; }
	if (message == WM_LBUTTONUP) { ReleaseCapture(); dragging = 0; }
	if (message == WM_MOUSEMOVE && dragging) {
		if (x > 32767) x -= 65536;
		if (y > 32767) y -= 65536;
		view_turn -= (x - drag_x) * 0.5;
		view_tilt = clamp(view_tilt - (y - drag_y) * 0.3, -80, 10);
		drag_x = x; drag_y = y;
	}
	if (message == WM_MOUSEWHEEL) {
		if (wParam > 0) view_dist *= 0.9; else view_dist *= 1.1;
	}
	return engine_message(window, message, wParam, lParam);
}

///////////////////////////////////////////////////////////////////////////////
// Building the window
///////////////////////////////////////////////////////////////////////////////
long window_font;

HWND add_box(char* kind, char* label, long style, int x, int y, int w, int h, int id)
{
	HWND box = CreateWindowEx(0, kind, label, WS_CHILD | WS_VISIBLE | style, x, y, w, h, hWnd, id, GetModuleHandle(NULL), NULL);
	SendMessage(box, WM_SETFONT, window_font, 1);
	return box;
}

void build_window()
{
	window_font = CreateFont(-13, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 5, 0, "Tahoma");

	add_box("STATIC", "Character (the FBX with skin)", 0, 12, 12, 328, 18, 0);
	box_model = add_box("EDIT", "", WS_BORDER | ES_READONLY | ES_AUTOHSCROLL, 12, 32, 244, 24, 0);
	add_box("BUTTON", "Browse...", 0, 264, 32, 76, 24, ID_MODEL_BROWSE);

	add_box("STATIC", "Animations (the FBX files without skin)", 0, 12, 70, 328, 18, 0);
	box_anims = add_box("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 12, 90, 328, 120, ID_ANIM_LIST);
	add_box("BUTTON", "Add...", 0, 12, 216, 76, 24, ID_ANIM_ADD);
	add_box("BUTTON", "Remove", 0, 94, 216, 76, 24, ID_ANIM_REMOVE);
	add_box("STATIC", "Name:", 0, 184, 220, 40, 18, 0);
	box_name = add_box("EDIT", "", WS_BORDER, 226, 216, 114, 24, ID_ANIM_NAME);

	add_box("STATIC", "Kind of model", 0, 12, 256, 328, 18, 0);
	box_baked = add_box("BUTTON", "Baked (MDL5): joints bend smoothly in every edition", BS_AUTORADIOBUTTON | WS_GROUP, 12, 276, 328, 20, ID_BAKED);
	box_bones = add_box("BUTTON", "Bones (MDL7): heads can turn, hands can hold things", BS_AUTORADIOBUTTON, 12, 298, 328, 20, ID_BONES);
	SendMessage(box_baked, BM_SETCHECK, 1, 0);

	add_box("STATIC", "Size (1 = as it is, 0.5 = half)", 0, 12, 334, 200, 18, 0);
	box_scale = add_box("EDIT", "1", WS_BORDER, 264, 330, 76, 24, 0);

	add_box("STATIC", "Save as", 0, 12, 366, 328, 18, 0);
	box_save = add_box("EDIT", "", WS_BORDER | ES_AUTOHSCROLL, 12, 386, 244, 24, 0);
	add_box("BUTTON", "Browse...", 0, 264, 386, 76, 24, ID_SAVE_BROWSE);

	box_convert = add_box("BUTTON", "Convert", 0, 12, 426, 328, 36, ID_CONVERT);

	add_box("STATIC", "Animations in the finished model (click one to play it)", 0, 12, 478, 328, 18, 0);
	box_play = add_box("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 12, 498, 328, 116, ID_PLAY_LIST);

	add_box("BUTTON", "< Previous", 0, VIEW_X, 460, 110, 28, ID_PREVIOUS);
	box_playing = add_box("STATIC", "", SS_CENTER, VIEW_X + 120, 466, VIEW_W - 240, 18, 0);
	add_box("BUTTON", "Next >", 0, VIEW_X + VIEW_W - 110, 460, 110, 28, ID_NEXT);

	box_messages = add_box("EDIT", "", WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY, VIEW_X, 498, VIEW_W, 116, 0);
	say("Drop your FBX files on this window, the character first. Or use the Browse and Add buttons.");
}

function main()
{
	static RECT view_area;                             // must be static: the engine keeps using it
	d3d_lockable = 1;                                  // lets the engine draw into a part of the window
	video_window(NULL, NULL, 16 + 32 + 64, "fbx2mdl");
	video_set(WIN_W, WIN_H, 32, 2);
	fps_max = 60;
	on_esc = NULL;
	mouse_pointer = 2;                                 // the normal arrow
	pdimouse = NULL;                                   // the engine leaves the mouse alone: it would keep pulling it to the middle
	vec_set(screen_color, vector(70, 62, 56));
	vec_set(sky_color, vector(70, 62, 56));
	level_load(NULL);
	wait(2);

	view_area.left = VIEW_X; view_area.top = VIEW_Y; view_area.right = VIEW_X + VIEW_W; view_area.bottom = VIEW_Y + VIEW_H;
	pRectTarget = &view_area;
	camera.size_x = VIEW_W; camera.size_y = VIEW_H;
	camera.arc = 45;

	SetWindowLong(hWnd, GWL_STYLE, GetWindowLong(hWnd, GWL_STYLE) | WS_CLIPCHILDREN);
	SetClassLong(hWnd, GCL_HBRBACKGROUND, COLOR_BTNFACE + 1);   // the grey of normal windows
	engine_message = on_message;                       // our clicks first, then the engine's own work
	on_message = window_message;
	build_window();
	DragAcceptFiles(hWnd, 1);
	SetClassLong(hWnd, GCL_HCURSOR, LoadCursor(NULL, IDC_ARROW));
	wait(3);                                           // the first frames fill the whole window: paint the controls after them
	RedrawWindow(hWnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);

	while (1) {
		if (want_convert) { want_convert = 0; convert_model(); }
		if (model && play_name[0]) {
			ent_animate(model, play_name, model.skill1, ANM_CYCLE);
			model.skill1 = cycle(model.skill1 + 100 * time_step / 16 / play_seconds(), 0, 100);
			floor_move += walking_speed() * time_step / 16;
		}
		draw_floor();
		vec_set(camera.x, vector(-view_dist, 0, 0));
		vec_rotate(camera.x, vector(view_turn, view_tilt, 0));
		if (model) camera.z += (model.max_z - model.min_z) * 0.5; else camera.z += 36;
		vec_set(camera.pan, vector(view_turn, view_tilt, 0));
		wait(1);
	}
}
