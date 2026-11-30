// Mania-Bongo-Cat-10K
// A minimal 10-key Bongo Cat desktop pet for Windows.
//
// Win32 + GDI+ only, no third-party libraries. base.png is the background;
// six groups of overlay PNGs are drawn on top of it and exactly one image of
// every group is visible at any time, chosen from the global key states.

#define NOMINMAX
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <gdiplus.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

using namespace Gdiplus;

namespace
{
    const wchar_t *const kAppTitle = L"Mania Bongo Cat 10K";
    const wchar_t *const kWindowClass = L"ManiaBongoCat10KWindow";

    // Icon resource id, see src/app.rc (generated from assets/icon.png).
    const int kIconResourceId = 101;

    const int kSlotCount = 10;
    const int kGroupCount = 6;
    const int kDefaultClientWidth = 640;
    const int kMinClientHeight = 120;

    // Group order is also the compositing order (base image first).
    const wchar_t *const kGroupNames[kGroupCount] = {
        L"left_left",
        L"left_right",
        L"right_left",
        L"right_right",
        L"left_tail",
        L"right_tail",
    };
    // Hands: idle, first key, second key, both keys. Tails: idle, key.
    const int kGroupStateCount[kGroupCount] = {4, 4, 4, 4, 2, 2};

    const wchar_t *const kDefaultKeyNames[kSlotCount] = {
        L"a",
        L"s",
        L"d",
        L"f",
        L"j",
        L"k",
        L"l",
        L";",
        L"space",
        L"space",
    };

    enum MenuId
    {
        kMenuTopmost = 101,
        kMenuReload,
        kMenuExit
    };

    const UINT kMsgStateChanged = WM_APP + 1;
    const UINT kMsgRecompute = WM_APP + 2;

    // ---------- globals ----------

    HINSTANCE g_instance = nullptr;
    HWND g_hwnd = nullptr;
    HHOOK g_hook = nullptr;
    HANDLE g_hookThread = nullptr;
    DWORD g_hookThreadId = 0;
    HANDLE g_hookReady = nullptr;

    bool g_chineseUI = false;
    bool g_topmost = false;
    std::wstring g_exeDir;
    std::wstring g_configPath;

    int g_imgWidth = 960;
    int g_imgHeight = 540;
    int g_borderX = 0; // non-client width
    int g_borderY = 0; // non-client height
    UINT g_dpi = 96;
    COLORREF g_background = RGB(32, 32, 32);

    // Client size when the current resize drag started, used to pick the resize axis.
    // Comparing against the live (already aspect-corrected) size would feed our own
    // correction back into the decision and make a corner drag oscillate.
    int g_resizeBaseWidth = 0;
    int g_resizeBaseHeight = 0;

    // g_keyDown and g_hookBits are owned by the keyboard hook thread; the UI thread
    // only reads the atomic snapshot. g_slotVk is atomic so both threads can read it.
    bool g_keyDown[256] = {};
    unsigned g_hookBits = 0;
    std::atomic<unsigned> g_stateSnapshot{0};
    std::atomic<int> g_slotVk[kSlotCount] = {};
    int g_groupState[kGroupCount] = {0, 0, 0, 0, 0, 0};

    Image *g_baseImage = nullptr;
    Image *g_groupImage[kGroupCount][4] = {};

    // The composite lives in a top-down 32bpp DIB so the window can show it with one
    // BitBlt (no GDI+ scaling) and the same memory can still be scaled when needed.
    HDC g_canvasDC = nullptr;
    HBITMAP g_canvasBitmap = nullptr;
    void *g_canvasBits = nullptr;
    bool g_compositeDirty = true;

    // Pre-rendered base and the opaque pixel bounds of every overlay, so a frame
    // restores the background with one blit and only touches the paws that exist.
    HDC g_baseDC = nullptr;
    HBITMAP g_baseBitmap = nullptr;

    struct ImageBounds
    {
        int left = 0;
        int top = 0;
        int right = 0;  // exclusive
        int bottom = 0; // exclusive
    };
    ImageBounds g_imageBounds[kGroupCount][4] = {};

    // ---------- small helpers ----------

    bool IsSpaceChar(wchar_t c)
    {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
    }

    std::wstring Trim(const std::wstring &s)
    {
        size_t begin = 0;
        size_t end = s.size();
        while (begin < end && IsSpaceChar(s[begin]))
            ++begin;
        while (end > begin && IsSpaceChar(s[end - 1]))
            --end;
        return s.substr(begin, end - begin);
    }

    std::wstring ToLowerAscii(std::wstring s)
    {
        for (wchar_t &c : s)
        {
            if (c >= L'A' && c <= L'Z')
                c = (wchar_t)(c - L'A' + L'a');
        }
        return s;
    }

    const wchar_t *Tr(const wchar_t *chinese, const wchar_t *english)
    {
        return g_chineseUI ? chinese : english;
    }

    void ShowMessage(const std::wstring &text, UINT flags)
    {
        MessageBoxW(g_hwnd, text.c_str(), kAppTitle, flags);
    }

    std::wstring ExeDirectory()
    {
        std::vector<wchar_t> buffer(MAX_PATH);
        for (;;)
        {
            DWORD length = GetModuleFileNameW(nullptr, buffer.data(), (DWORD)buffer.size());
            if (length == 0)
                return L".";
            if (length < buffer.size())
            {
                std::wstring path(buffer.data(), length);
                size_t slash = path.find_last_of(L"\\/");
                return slash == std::wstring::npos ? L"." : path.substr(0, slash);
            }
            buffer.resize(buffer.size() * 2);
        }
    }

    bool IsChineseUI()
    {
        return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    }

    // ---------- key names ----------

    int LookupNamedKey(const std::wstring &name)
    {
        static const struct Entry
        {
            const wchar_t *name;
            int vk;
        } kEntries[] = {
            {L"space", VK_SPACE},
            {L"enter", VK_RETURN},
            {L"return", VK_RETURN},
            {L"tab", VK_TAB},
            {L"esc", VK_ESCAPE},
            {L"escape", VK_ESCAPE},
            {L"backspace", VK_BACK},
            {L"delete", VK_DELETE},
            {L"del", VK_DELETE},
            {L"insert", VK_INSERT},
            {L"ins", VK_INSERT},
            {L"home", VK_HOME},
            {L"end", VK_END},
            {L"pageup", VK_PRIOR},
            {L"pagedown", VK_NEXT},
            {L"up", VK_UP},
            {L"down", VK_DOWN},
            {L"left", VK_LEFT},
            {L"right", VK_RIGHT},
            {L"shift", VK_SHIFT},
            {L"ctrl", VK_CONTROL},
            {L"control", VK_CONTROL},
            {L"alt", VK_MENU},
            {L"win", VK_LWIN},
            {L"windows", VK_LWIN},
            {L"capslock", VK_CAPITAL},
            {L"numlock", VK_NUMLOCK},
            {L"scrolllock", VK_SCROLL},
            {L"minus", VK_OEM_MINUS},
            {L"equal", VK_OEM_PLUS},
            {L"comma", VK_OEM_COMMA},
            {L"period", VK_OEM_PERIOD},
            {L"slash", VK_OEM_2},
            {L"semicolon", VK_OEM_1},
            {L"quote", VK_OEM_7},
            {L"backslash", VK_OEM_5},
            {L"lbracket", VK_OEM_4},
            {L"rbracket", VK_OEM_6},
            {L"backquote", VK_OEM_3},
            {L"numpadadd", VK_ADD},
            {L"numpadsub", VK_SUBTRACT},
            {L"numpadmul", VK_MULTIPLY},
            {L"numpaddiv", VK_DIVIDE},
            {L"numpaddec", VK_DECIMAL},
            {L"numpadenter", VK_RETURN},
        };
        for (const Entry &entry : kEntries)
        {
            if (name == entry.name)
                return entry.vk;
        }
        return 0;
    }

    // Returns a virtual-key code for a name from config.txt, or 0 if unknown.
    int VkFromName(const std::wstring &raw)
    {
        const std::wstring name = ToLowerAscii(Trim(raw));
        if (name.empty())
            return 0;

        if (name.size() == 1)
        {
            const wchar_t c = name[0];
            if (c >= L'a' && c <= L'z')
                return (int)(c - L'a' + L'A');
            if (c >= L'0' && c <= L'9')
                return (int)c;
            switch (c)
            {
            case L';':
                return VK_OEM_1;
            case L'=':
                return VK_OEM_PLUS;
            case L',':
                return VK_OEM_COMMA;
            case L'-':
                return VK_OEM_MINUS;
            case L'.':
                return VK_OEM_PERIOD;
            case L'/':
                return VK_OEM_2;
            case L'`':
                return VK_OEM_3;
            case L'[':
                return VK_OEM_4;
            case L'\\':
                return VK_OEM_5;
            case L']':
                return VK_OEM_6;
            case L'\'':
                return VK_OEM_7;
            default:
                return 0;
            }
        }

        if (name[0] == L'f' && name.size() <= 3)
        {
            int number = 0;
            bool digits = true;
            for (size_t i = 1; i < name.size(); ++i)
            {
                const wchar_t c = name[i];
                if (c < L'0' || c > L'9')
                {
                    digits = false;
                    break;
                }
                number = number * 10 + (c - L'0');
            }
            if (digits && number >= 1 && number <= 24)
                return VK_F1 + number - 1;
        }

        const std::wstring numpadPrefix = L"numpad";
        if (name.size() == numpadPrefix.size() + 1 && name.compare(0, numpadPrefix.size(), numpadPrefix) == 0)
        {
            const wchar_t c = name.back();
            if (c >= L'0' && c <= L'9')
                return VK_NUMPAD0 + (c - L'0');
        }

        return LookupNamedKey(name);
    }

    // ---------- image loading ----------

    Image *LoadPng(const std::wstring &path)
    {
        Image *image = Image::FromFile(path.c_str(), FALSE);
        if (!image)
            return nullptr;
        if (image->GetLastStatus() != Ok)
        {
            delete image;
            return nullptr;
        }
        return image;
    }

    std::wstring StateSuffix(int state)
    {
        return state == 0 ? L"_idle" : L"_" + std::to_wstring(state);
    }

    bool LoadAssets(std::wstring &error)
    {
        const std::wstring assetsDir = g_exeDir + L"\\assets\\";
        std::wstring missing;

        Bitmap *base = Bitmap::FromFile((assetsDir + L"base.png").c_str(), FALSE);
        if (!base || base->GetLastStatus() != Ok)
        {
            delete base;
            missing += L"assets\\base.png\n";
        }
        else
        {
            g_baseImage = base;
        }

        for (int group = 0; group < kGroupCount; ++group)
        {
            for (int state = 0; state < kGroupStateCount[group]; ++state)
            {
                const std::wstring relative =
                    std::wstring(L"assets\\") + kGroupNames[group] + StateSuffix(state) + L".png";
                Image *image = LoadPng(assetsDir + kGroupNames[group] + StateSuffix(state) + L".png");
                if (!image)
                {
                    missing += relative + L"\n";
                }
                else
                {
                    g_groupImage[group][state] = image;
                }
            }
        }

        if (missing.empty())
            return true;

        std::wstring message = Tr(
            L"找不到下面这些图片（应该放在 exe 旁边的 assets 文件夹里）：\n\n",
            L"These image files are missing (they belong in the assets folder next to the exe):\n\n");
        message += missing;
        message += Tr(
            L"\n请确认 assets 文件夹没有被改名或删除，图片文件名要与原来一致。",
            L"\nMake sure the assets folder exists and the file names are unchanged.");
        error = message;
        return false;
    }

    // Finds the bounding box of pixels with any alpha, so an overlay can be drawn
    // without touching the fully transparent rest of its canvas.
    bool ComputeImageBounds(Image *image, ImageBounds &bounds)
    {
        Bitmap *bitmap = static_cast<Bitmap *>(image);
        const int width = (int)bitmap->GetWidth();
        const int height = (int)bitmap->GetHeight();
        if (width <= 0 || height <= 0)
            return false;

        Rect rect(0, 0, width, height);
        BitmapData data = {};
        if (bitmap->LockBits(&rect, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok)
            return false;

        int left = width;
        int top = height;
        int right = -1;
        int bottom = -1;
        for (int y = 0; y < height; ++y)
        {
            const ARGB *row = (const ARGB *)((const BYTE *)data.Scan0 + (size_t)y * data.Stride);
            for (int x = 0; x < width; ++x)
            {
                if ((row[x] >> 24) != 0)
                {
                    if (x < left)
                        left = x;
                    if (x > right)
                        right = x;
                    if (y < top)
                        top = y;
                    if (y > bottom)
                        bottom = y;
                }
            }
        }
        bitmap->UnlockBits(&data);

        if (right < left || bottom < top)
        {
            bounds = ImageBounds{};
        }
        else
        {
            bounds.left = left;
            bounds.top = top;
            bounds.right = right + 1;
            bounds.bottom = bottom + 1;
        }
        return true;
    }

    bool CreateComposite()
    {
        g_imgWidth = (int)g_baseImage->GetWidth();
        g_imgHeight = (int)g_baseImage->GetHeight();
        if (g_imgWidth <= 0 || g_imgHeight <= 0)
            return false;

        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = g_imgWidth;
        info.bmiHeader.biHeight = -g_imgHeight; // top-down, matches GDI+ row order
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;

        g_canvasDC = CreateCompatibleDC(nullptr);
        if (!g_canvasDC)
            return false;
        g_canvasBitmap = CreateDIBSection(g_canvasDC, &info, DIB_RGB_COLORS, &g_canvasBits, nullptr, 0);
        if (!g_canvasBitmap)
            return false;
        SelectObject(g_canvasDC, g_canvasBitmap);

        // Pre-render the base once; every frame starts by copying it.
        g_baseDC = CreateCompatibleDC(nullptr);
        if (!g_baseDC)
            return false;
        g_baseBitmap = CreateDIBSection(g_baseDC, &info, DIB_RGB_COLORS, nullptr, nullptr, 0);
        if (!g_baseBitmap)
            return false;
        SelectObject(g_baseDC, g_baseBitmap);
        {
            Graphics graphics(g_baseDC);
            graphics.SetCompositingMode(CompositingModeSourceOver);
            graphics.SetInterpolationMode(InterpolationModeNearestNeighbor);
            graphics.DrawImage(g_baseImage, RectF(0, 0, (float)g_imgWidth, (float)g_imgHeight));
        }

        for (int group = 0; group < kGroupCount; ++group)
        {
            for (int state = 0; state < kGroupStateCount[group]; ++state)
            {
                if (g_groupImage[group][state])
                {
                    ComputeImageBounds(g_groupImage[group][state], g_imageBounds[group][state]);
                }
            }
        }

        // Use the top-left pixel of the base image for the letterbox background.
        Color corner(0, 0, 0, 0);
        if (static_cast<Bitmap *>(g_baseImage)->GetPixel(0, 0, &corner) == Ok && corner.GetA() == 255)
        {
            g_background = RGB(corner.GetR(), corner.GetG(), corner.GetB());
        }
        return true;
    }

    void ApplyStateSnapshot();

    void RebuildComposite()
    {
        if (!g_canvasDC || !g_baseDC)
            return;
        ApplyStateSnapshot();
        BitBlt(g_canvasDC, 0, 0, g_imgWidth, g_imgHeight, g_baseDC, 0, 0, SRCCOPY);

        Graphics graphics(g_canvasDC);
        graphics.SetCompositingMode(CompositingModeSourceOver);
        graphics.SetInterpolationMode(InterpolationModeNearestNeighbor);
        for (int group = 0; group < kGroupCount; ++group)
        {
            const int state = g_groupState[group];
            Image *image = g_groupImage[group][state];
            if (!image)
                continue;
            const ImageBounds &bounds = g_imageBounds[group][state];
            const int width = bounds.right - bounds.left;
            const int height = bounds.bottom - bounds.top;
            if (width <= 0 || height <= 0)
                continue;
            const RectF destination((REAL)bounds.left, (REAL)bounds.top, (REAL)width, (REAL)height);
            graphics.DrawImage(image, destination, (REAL)bounds.left, (REAL)bounds.top,
                               (REAL)width, (REAL)height, UnitPixel);
        }
    }

    void ReleaseImages()
    {
        if (g_canvasDC)
        {
            DeleteDC(g_canvasDC);
            g_canvasDC = nullptr;
        }
        if (g_canvasBitmap)
        {
            DeleteObject(g_canvasBitmap);
            g_canvasBitmap = nullptr;
            g_canvasBits = nullptr;
        }
        if (g_baseDC)
        {
            DeleteDC(g_baseDC);
            g_baseDC = nullptr;
        }
        if (g_baseBitmap)
        {
            DeleteObject(g_baseBitmap);
            g_baseBitmap = nullptr;
        }
        delete g_baseImage;
        g_baseImage = nullptr;
        for (int group = 0; group < kGroupCount; ++group)
        {
            for (int state = 0; state < 4; ++state)
            {
                delete g_groupImage[group][state];
                g_groupImage[group][state] = nullptr;
            }
        }
    }

    // ---------- key state ----------

    bool IsKeyDown(int vk)
    {
        return vk > 0 && vk < 256 && g_keyDown[vk];
    }

    bool SlotDown(int vk)
    {
        switch (vk)
        {
        case VK_SHIFT:
            return IsKeyDown(VK_LSHIFT) || IsKeyDown(VK_RSHIFT);
        case VK_CONTROL:
            return IsKeyDown(VK_LCONTROL) || IsKeyDown(VK_RCONTROL);
        case VK_MENU:
            return IsKeyDown(VK_LMENU) || IsKeyDown(VK_RMENU);
        case VK_LWIN:
            return IsKeyDown(VK_LWIN) || IsKeyDown(VK_RWIN);
        default:
            return IsKeyDown(vk);
        }
    }

    int HandState(bool first, bool second)
    {
        return first && second ? 3 : first ? 1
                                 : second  ? 2
                                           : 0;
    }

    // Six group states packed into two bits each; called on the hook thread.
    unsigned ComputeStateBits()
    {
        int vk[kSlotCount];
        for (int slot = 0; slot < kSlotCount; ++slot)
        {
            vk[slot] = g_slotVk[slot].load(std::memory_order_relaxed);
        }
        const int state[kGroupCount] = {
            HandState(SlotDown(vk[0]), SlotDown(vk[1])),
            HandState(SlotDown(vk[2]), SlotDown(vk[3])),
            HandState(SlotDown(vk[4]), SlotDown(vk[5])),
            HandState(SlotDown(vk[6]), SlotDown(vk[7])),
            SlotDown(vk[8]) ? 1 : 0,
            SlotDown(vk[9]) ? 1 : 0,
        };
        unsigned bits = 0;
        for (int group = 0; group < kGroupCount; ++group)
        {
            bits |= (unsigned)state[group] << (2 * group);
        }
        return bits;
    }

    // Publish only when the visible combination changes.
    void PublishStateBits()
    {
        const unsigned bits = ComputeStateBits();
        if (bits == g_hookBits)
            return;
        g_hookBits = bits;
        g_stateSnapshot.store(bits, std::memory_order_relaxed);
        if (g_hwnd)
            PostMessageW(g_hwnd, kMsgStateChanged, 0, 0);
    }

    void ApplyStateSnapshot()
    {
        const unsigned bits = g_stateSnapshot.load(std::memory_order_relaxed);
        for (int group = 0; group < kGroupCount; ++group)
        {
            g_groupState[group] = (int)((bits >> (2 * group)) & 3u);
        }
    }

    LRESULT CALLBACK KeyboardProc(int code, WPARAM wparam, LPARAM lparam)
    {
        if (code == HC_ACTION)
        {
            const KBDLLHOOKSTRUCT *info = (const KBDLLHOOKSTRUCT *)lparam;
            const bool down = wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN;
            const bool up = wparam == WM_KEYUP || wparam == WM_SYSKEYUP;
            if ((down || up) && info->vkCode < 256)
            {
                if (g_keyDown[info->vkCode] != down)
                {
                    g_keyDown[info->vkCode] = down;
                    PublishStateBits();
                }
            }
        }
        return CallNextHookEx(nullptr, code, wparam, lparam);
    }

    // The low-level hook lives on its own thread so rendering can never delay it.
    DWORD WINAPI HookThreadProc(LPVOID)
    {
        g_hookThreadId = GetCurrentThreadId();
        g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, GetModuleHandleW(nullptr), 0);
        SetEvent(g_hookReady);
        if (!g_hook)
            return 1;

        MSG message = {};
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            if (message.message == kMsgRecompute)
            {
                PublishStateBits();
                continue;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        UnhookWindowsHookEx(g_hook);
        g_hook = nullptr;
        return 0;
    }

    // ---------- config.txt ----------

    const wchar_t *const kConfigHeader =
        LR"(# Mania-Bongo-Cat-10K 键位配置
# ============================================================
# 每行一个键，格式：编号=按键名
#   编号 1~10 对应小猫的 10 个键；同一个键可以绑给多个编号
#   （默认的空格就同时绑在 9 和 10 上）。
# 按键名统一小写：
#   单个字符：a ~ z、0 ~ 9、; = , - . / ` [ ] \ '
#   名称：space 空格、enter 回车、tab、esc、backspace、delete、
#         insert、home、end、pageup、pagedown、up、down、left、right、
#         shift、ctrl、alt、win、capslock、f1 ~ f24、numpad0 ~ 9
# 改完保存，然后在窗口上点右键，选择“重新加载键位”。
# ============================================================
)";

    const wchar_t *const kConfigFooter =
        LR"(
# English: one "number=keyname" per line, numbers 1-10, duplicates
# allowed. Names: single characters, or space, enter, tab, esc,
# backspace, delete, insert, home, end, pageup, pagedown, up, down,
# left, right, shift, ctrl, alt, win, capslock, f1-f24, numpad0-9.
# Save, then right-click the window and choose "Reload keymap".
)";

    std::wstring DefaultConfigText()
    {
        std::wstring text = kConfigHeader;
        for (int slot = 0; slot < kSlotCount; ++slot)
        {
            text += std::to_wstring(slot + 1) + L"=" + kDefaultKeyNames[slot] + L"\n";
        }
        text += kConfigFooter;
        return text;
    }

    void WriteDefaultConfig()
    {
        const std::wstring text = DefaultConfigText();
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
        if (bytes <= 0)
            return;

        std::string utf8((size_t)bytes, '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), utf8.data(), bytes, nullptr, nullptr);

        HANDLE file = CreateFileW(g_configPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return;

        const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
        DWORD written = 0;
        WriteFile(file, bom, sizeof(bom), &written, nullptr);
        WriteFile(file, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
        CloseHandle(file);
    }

    enum class ConfigLoad
    {
        Ok,
        Missing,
        Failed
    };

    ConfigLoad ReadConfigText(std::wstring &text)
    {
        if (GetFileAttributesW(g_configPath.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            return ConfigLoad::Missing;
        }
        HANDLE file = CreateFileW(g_configPath.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return ConfigLoad::Failed;

        LARGE_INTEGER size;
        if (!GetFileSizeEx(file, &size) || size.QuadPart > (1 << 20))
        {
            CloseHandle(file);
            return ConfigLoad::Failed;
        }

        std::string bytes((size_t)size.QuadPart, '\0');
        DWORD got = 0;
        const BOOL ok = bytes.empty() || ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr);
        CloseHandle(file);
        if (!ok)
            return ConfigLoad::Failed;
        bytes.resize(got);

        if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF &&
            (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF)
        {
            bytes.erase(0, 3);
        }

        UINT codePage = CP_UTF8;
        DWORD flags = MB_ERR_INVALID_CHARS;
        int wideLength = MultiByteToWideChar(codePage, flags, bytes.data(), (int)bytes.size(), nullptr, 0);
        if (wideLength <= 0)
        {
            codePage = CP_ACP;
            wideLength = MultiByteToWideChar(codePage, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
        }
        if (wideLength <= 0)
        {
            text.clear();
            return ConfigLoad::Ok;
        }
        text.resize((size_t)wideLength);
        MultiByteToWideChar(codePage, codePage == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0,
                            bytes.data(), (int)bytes.size(), text.data(), wideLength);
        return ConfigLoad::Ok;
    }

    std::wstring LineError(int line, const std::wstring &detail)
    {
        if (g_chineseUI)
        {
            return L"config.txt 第 " + std::to_wstring(line) + L" 行有问题：\n" + detail +
                   L"\n\n可以参照 config.txt 开头的注释。";
        }
        return L"config.txt line " + std::to_wstring(line) + L":\n" + detail +
               L"\n\nSee the comments at the top of config.txt.";
    }

    bool ParseKeymap(const std::wstring &text, int outVk[kSlotCount], std::wstring &error)
    {
        for (int slot = 0; slot < kSlotCount; ++slot)
        {
            outVk[slot] = VkFromName(kDefaultKeyNames[slot]);
        }

        size_t position = 0;
        int lineNumber = 0;
        while (position < text.size())
        {
            const size_t newline = text.find(L'\n', position);
            std::wstring line = newline == std::wstring::npos
                                    ? text.substr(position)
                                    : text.substr(position, newline - position);
            position = newline == std::wstring::npos ? text.size() : newline + 1;
            ++lineNumber;

            const size_t comment = line.find(L'#');
            if (comment != std::wstring::npos)
                line.erase(comment);
            line = Trim(line);
            if (line.empty())
                continue;

            const size_t equals = line.find(L'=');
            if (equals == std::wstring::npos)
            {
                error = LineError(lineNumber, Tr(L"这一行缺少 = 号（正确写法例如 1=a）。",
                                                 L"This line has no \"=\" (for example 1=a)."));
                return false;
            }

            const std::wstring indexText = Trim(line.substr(0, equals));
            const std::wstring keyText = Trim(line.substr(equals + 1));
            wchar_t *end = nullptr;
            const long index = std::wcstol(indexText.c_str(), &end, 10);
            if (end == indexText.c_str() || *end != L'\0' || index < 1 || index > kSlotCount)
            {
                error = LineError(lineNumber, Tr(L"编号必须是 1 ~ 10 之间的数字。",
                                                 L"The number must be between 1 and 10."));
                return false;
            }

            const int vk = VkFromName(keyText);
            if (vk == 0)
            {
                error = LineError(lineNumber,
                                  Tr(L"不认识的按键名“", L"Unknown key name \"") + keyText +
                                      Tr(L"”。", L"\"."));
                return false;
            }
            outVk[index - 1] = vk;
        }
        return true;
    }

    void LoadKeymapAtStartup()
    {
        std::wstring text;
        std::wstring error;
        const ConfigLoad result = ReadConfigText(text);

        if (result == ConfigLoad::Missing)
        {
            WriteDefaultConfig();
            for (int slot = 0; slot < kSlotCount; ++slot)
            {
                g_slotVk[slot].store(VkFromName(kDefaultKeyNames[slot]), std::memory_order_relaxed);
            }
            return;
        }
        if (result == ConfigLoad::Failed)
        {
            ShowMessage(Tr(L"无法读取 config.txt，已使用默认键位。",
                           L"config.txt could not be read; using the default keymap."),
                        MB_ICONWARNING);
            for (int slot = 0; slot < kSlotCount; ++slot)
            {
                g_slotVk[slot].store(VkFromName(kDefaultKeyNames[slot]), std::memory_order_relaxed);
            }
            return;
        }

        int parsed[kSlotCount];
        if (ParseKeymap(text, parsed, error))
        {
            for (int slot = 0; slot < kSlotCount; ++slot)
            {
                g_slotVk[slot].store(parsed[slot], std::memory_order_relaxed);
            }
        }
        else
        {
            ShowMessage(error, MB_ICONERROR);
        }
    }

    void ReloadKeymap()
    {
        std::wstring text;
        std::wstring error;
        const ConfigLoad result = ReadConfigText(text);

        if (result == ConfigLoad::Missing)
        {
            WriteDefaultConfig();
            for (int slot = 0; slot < kSlotCount; ++slot)
            {
                g_slotVk[slot].store(VkFromName(kDefaultKeyNames[slot]), std::memory_order_relaxed);
            }
            if (g_hookThreadId)
                PostThreadMessageW(g_hookThreadId, kMsgRecompute, 0, 0);
            ShowMessage(Tr(L"config.txt 找不到了，已重新生成一份默认配置。",
                           L"config.txt was missing, so a default one was written."),
                        MB_ICONINFORMATION);
        }
        else if (result == ConfigLoad::Failed)
        {
            ShowMessage(Tr(L"无法读取 config.txt。", L"config.txt could not be read."), MB_ICONERROR);
            return;
        }
        else
        {
            int parsed[kSlotCount];
            if (!ParseKeymap(text, parsed, error))
            {
                ShowMessage(error, MB_ICONERROR);
                return;
            }
            for (int slot = 0; slot < kSlotCount; ++slot)
            {
                g_slotVk[slot].store(parsed[slot], std::memory_order_relaxed);
            }
            if (g_hookThreadId)
                PostThreadMessageW(g_hookThreadId, kMsgRecompute, 0, 0);
        }

        g_compositeDirty = true;
        if (g_hwnd)
            InvalidateRect(g_hwnd, nullptr, FALSE);
    }

    // ---------- window ----------

    LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);

    template <typename Function>
    Function LoadUser32Proc(const char *name)
    {
        return reinterpret_cast<Function>(
            reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"user32.dll"), name)));
    }

    UINT QueryDpi(HWND hwnd)
    {
        typedef UINT(WINAPI * GetDpiForWindowFn)(HWND);
        static GetDpiForWindowFn getDpiForWindow = LoadUser32Proc<GetDpiForWindowFn>("GetDpiForWindow");
        if (getDpiForWindow && hwnd)
            return getDpiForWindow(hwnd);

        HDC dc = GetDC(nullptr);
        const UINT dpi = dc ? (UINT)GetDeviceCaps(dc, LOGPIXELSX) : 96;
        if (dc)
            ReleaseDC(nullptr, dc);
        return dpi ? dpi : 96;
    }

    void EnableDpiAwareness()
    {
        typedef BOOL(WINAPI * SetProcessDpiAwarenessContextFn)(HANDLE);
        static SetProcessDpiAwarenessContextFn setContext =
            LoadUser32Proc<SetProcessDpiAwarenessContextFn>("SetProcessDpiAwarenessContext");
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        if (setContext && setContext((HANDLE)-4))
            return;
        SetProcessDPIAware();
    }

    void AdjustWindowRectForDpi(RECT *rect, DWORD style, UINT dpi)
    {
        typedef BOOL(WINAPI * AdjustWindowRectExForDpiFn)(LPRECT, DWORD, BOOL, DWORD, UINT);
        static AdjustWindowRectExForDpiFn adjust =
            LoadUser32Proc<AdjustWindowRectExForDpiFn>("AdjustWindowRectExForDpi");
        if (adjust)
        {
            adjust(rect, style, FALSE, 0, dpi);
        }
        else
        {
            AdjustWindowRectEx(rect, style, FALSE, 0);
        }
    }

    void UpdateBorders()
    {
        if (!g_hwnd)
            return;
        RECT windowRect = {};
        RECT clientRect = {};
        GetWindowRect(g_hwnd, &windowRect);
        GetClientRect(g_hwnd, &clientRect);
        g_borderX = (windowRect.right - windowRect.left) - (clientRect.right - clientRect.left);
        g_borderY = (windowRect.bottom - windowRect.top) - (clientRect.bottom - clientRect.top);
    }

    HICON LoadAppIcon(int size)
    {
        return (HICON)LoadImageW(g_instance, MAKEINTRESOURCEW(kIconResourceId), IMAGE_ICON,
                                 size, size, 0);
    }

    bool CreateMainWindow()
    {
        WNDCLASSEXW windowClass = {};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = WndProc;
        windowClass.hInstance = g_instance;
        windowClass.hIcon = LoadAppIcon(GetSystemMetrics(SM_CXICON));
        windowClass.hIconSm = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.hbrBackground = CreateSolidBrush(g_background);
        windowClass.lpszClassName = kWindowClass;

        if (!RegisterClassExW(&windowClass))
            return false;

        g_dpi = QueryDpi(nullptr);
        int clientWidth = MulDiv(kDefaultClientWidth, (int)g_dpi, 96);
        int clientHeight = (int)std::lround(clientWidth * (double)g_imgHeight / g_imgWidth);

        RECT rect = {0, 0, clientWidth, clientHeight};
        AdjustWindowRectForDpi(&rect, WS_OVERLAPPEDWINDOW, g_dpi);

        RECT workArea = {};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        const int width = rect.right - rect.left;
        const int height = rect.bottom - rect.top;
        const int x = workArea.left + ((workArea.right - workArea.left) - width) / 2;
        const int y = workArea.top + ((workArea.bottom - workArea.top) - height) / 2;

        g_hwnd = CreateWindowExW(0, kWindowClass, kAppTitle, WS_OVERLAPPEDWINDOW,
                                 x, y, width, height, nullptr, nullptr, g_instance, nullptr);
        if (g_hwnd && g_topmost)
        {
            SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return g_hwnd != nullptr;
    }

    void PaintWindow(HWND hwnd)
    {
        PAINTSTRUCT paint = {};
        HDC dc = BeginPaint(hwnd, &paint);

        RECT client = {};
        GetClientRect(hwnd, &client);
        const int width = client.right - client.left;
        const int height = client.bottom - client.top;
        if (width > 0 && height > 0 && g_canvasDC)
        {
            if (g_compositeDirty)
            {
                RebuildComposite();
                g_compositeDirty = false;
            }
            if (width == g_imgWidth && height == g_imgHeight)
            {
                // Native size: one blit, no per-frame allocations or scaling.
                BitBlt(dc, 0, 0, width, height, g_canvasDC, 0, 0, SRCCOPY);
            }
            else
            {
                HDC memory = CreateCompatibleDC(dc);
                HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
                HGDIOBJ previous = SelectObject(memory, bitmap);

                HBRUSH brush = CreateSolidBrush(g_background);
                RECT full = {0, 0, width, height};
                FillRect(memory, &full, brush);
                DeleteObject(brush);

                // Wrap the canvas DIB (top-down, no alpha) so GDI+ can scale it.
                Bitmap source(g_imgWidth, g_imgHeight, g_imgWidth * 4, PixelFormat32bppRGB,
                              (BYTE *)g_canvasBits);
                const double ratio = (double)g_imgWidth / g_imgHeight;
                double drawWidth = width;
                double drawHeight = height;
                if (drawWidth / drawHeight > ratio)
                {
                    drawWidth = drawHeight * ratio;
                }
                else
                {
                    drawHeight = drawWidth / ratio;
                }
                const RectF destination((float)((width - drawWidth) * 0.5),
                                        (float)((height - drawHeight) * 0.5),
                                        (float)drawWidth, (float)drawHeight);

                Graphics graphics(memory);
                graphics.SetCompositingMode(CompositingModeSourceOver);
                graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                graphics.SetPixelOffsetMode(PixelOffsetModeHalf);
                graphics.DrawImage(&source, destination);

                BitBlt(dc, 0, 0, width, height, memory, 0, 0, SRCCOPY);
                SelectObject(memory, previous);
                DeleteObject(bitmap);
                DeleteDC(memory);
            }
        }

        EndPaint(hwnd, &paint);
    }

    LRESULT HandleSizing(WPARAM edge, RECT *rect)
    {
        const double ratio = (double)g_imgWidth / g_imgHeight;
        const int minClientHeight = MulDiv(kMinClientHeight, (int)g_dpi, 96);
        const int minClientWidth = (int)std::lround(minClientHeight * ratio);

        int width = (rect->right - rect->left) - g_borderX;
        int height = (rect->bottom - rect->top) - g_borderY;

        const bool verticalOnly = edge == WMSZ_TOP || edge == WMSZ_BOTTOM;
        const bool horizontalOnly = edge == WMSZ_LEFT || edge == WMSZ_RIGHT;
        bool useHeight = verticalOnly;
        if (!verticalOnly && !horizontalOnly)
        {
            // Corner drag: follow the axis that moved the most since the drag started.
            RECT current = {};
            GetWindowRect(g_hwnd, &current);
            const int baseWidth = g_resizeBaseWidth > 0 ? g_resizeBaseWidth
                                                        : (current.right - current.left) - g_borderX;
            const int baseHeight = g_resizeBaseHeight > 0 ? g_resizeBaseHeight
                                                          : (current.bottom - current.top) - g_borderY;
            const int proposedWidth = (rect->right - rect->left) - g_borderX;
            const int proposedHeight = (rect->bottom - rect->top) - g_borderY;
            const double deltaWidth =
                baseWidth > 0 ? std::fabs((proposedWidth - baseWidth) / (double)baseWidth) : 0.0;
            const double deltaHeight =
                baseHeight > 0 ? std::fabs((proposedHeight - baseHeight) / (double)baseHeight) : 0.0;
            useHeight = deltaHeight > deltaWidth;
        }

        if (useHeight)
        {
            height = std::max(height, minClientHeight);
            width = (int)std::lround(height * ratio);
        }
        else
        {
            width = std::max(width, minClientWidth);
            height = (int)std::lround(width / ratio);
        }

        if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT)
        {
            rect->top = rect->bottom - (height + g_borderY);
        }
        else
        {
            rect->bottom = rect->top + (height + g_borderY);
        }
        if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT)
        {
            rect->left = rect->right - (width + g_borderX);
        }
        else
        {
            rect->right = rect->left + (width + g_borderX);
        }
        return TRUE;
    }

    void ShowContextMenu(HWND hwnd)
    {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING | (g_topmost ? MF_CHECKED : 0), kMenuTopmost,
                    Tr(L"置顶", L"Always on top"));
        AppendMenuW(menu, MF_STRING, kMenuReload, Tr(L"重新加载键位", L"Reload keymap"));
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuExit, Tr(L"退出", L"Exit"));

        POINT cursor = {};
        GetCursorPos(&cursor);
        SetForegroundWindow(hwnd);
        const int command =
            (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, cursor.x, cursor.y, 0, hwnd, nullptr);
        DestroyMenu(menu);
        if (command)
            SendMessageW(hwnd, WM_COMMAND, (WPARAM)command, 0);
    }

    void OnMenuCommand(int command)
    {
        switch (command)
        {
        case kMenuTopmost:
            g_topmost = !g_topmost;
            SetWindowPos(g_hwnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            break;
        case kMenuReload:
            ReloadKeymap();
            break;
        case kMenuExit:
            DestroyWindow(g_hwnd);
            break;
        default:
            break;
        }
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        switch (message)
        {
        case kMsgStateChanged:
        {
            // Only mark the canvas dirty: WM_PAINT follows once the whole burst
            // of key messages has been handled, so a 7-key chord is composited
            // once instead of once per key.
            MSG pending = {};
            while (PeekMessageW(&pending, hwnd, kMsgStateChanged, kMsgStateChanged, PM_REMOVE))
            {
            }
            g_compositeDirty = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_PAINT:
            PaintWindow(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_SIZE:
            UpdateBorders();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_ENTERSIZEMOVE:
        {
            RECT client = {};
            GetClientRect(hwnd, &client);
            g_resizeBaseWidth = client.right;
            g_resizeBaseHeight = client.bottom;
            return 0;
        }

        case WM_EXITSIZEMOVE:
            g_resizeBaseWidth = 0;
            g_resizeBaseHeight = 0;
            return 0;

        case WM_SIZING:
            return HandleSizing(wparam, (RECT *)lparam);

        case WM_GETMINMAXINFO:
        {
            MINMAXINFO *info = (MINMAXINFO *)lparam;
            const int minClientHeight = MulDiv(kMinClientHeight, (int)g_dpi, 96);
            const int minClientWidth =
                (int)std::lround(minClientHeight * (double)g_imgWidth / g_imgHeight);
            info->ptMinTrackSize.x = minClientWidth + g_borderX;
            info->ptMinTrackSize.y = minClientHeight + g_borderY;
            return 0;
        }

        case WM_DPICHANGED:
        {
            g_dpi = HIWORD(wparam);
            const RECT *suggested = (const RECT *)lparam;
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_CONTEXTMENU:
            ShowContextMenu(hwnd);
            return 0;

        case WM_COMMAND:
            OnMenuCommand(LOWORD(wparam));
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, message, wparam, lparam);
        }
    }

    void Cleanup()
    {
        if (g_hookThread)
        {
            PostThreadMessageW(g_hookThreadId, WM_QUIT, 0, 0);
            WaitForSingleObject(g_hookThread, 2000);
            CloseHandle(g_hookThread);
            g_hookThread = nullptr;
            g_hookThreadId = 0;
        }
        if (g_hook)
        {
            UnhookWindowsHookEx(g_hook);
            g_hook = nullptr;
        }
        if (g_hookReady)
        {
            CloseHandle(g_hookReady);
            g_hookReady = nullptr;
        }
        ReleaseImages();
    }

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    g_instance = instance;
    g_chineseUI = IsChineseUI();
    g_exeDir = ExeDirectory();
    g_configPath = g_exeDir + L"\\config.txt";

    // Build helper: write a fresh default config.txt and exit.
    int argumentCount = 0;
    LPWSTR *arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (arguments)
    {
        const bool writeConfig = argumentCount > 1 && std::wcscmp(arguments[1], L"--write-config") == 0;
        LocalFree(arguments);
        if (writeConfig)
        {
            WriteDefaultConfig();
            return 0;
        }
    }

    EnableDpiAwareness();

    GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    if (GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr) != Ok)
    {
        MessageBoxW(nullptr, L"GDI+ failed to start.", kAppTitle, MB_ICONERROR);
        return 1;
    }

    std::wstring error;
    if (!LoadAssets(error))
    {
        MessageBoxW(nullptr, error.c_str(), kAppTitle, MB_ICONERROR);
        ReleaseImages();
        GdiplusShutdown(gdiplusToken);
        return 1;
    }
    if (!CreateComposite())
    {
        MessageBoxW(nullptr, L"Could not create the composite image.", kAppTitle, MB_ICONERROR);
        ReleaseImages();
        GdiplusShutdown(gdiplusToken);
        return 1;
    }

    for (int slot = 0; slot < kSlotCount; ++slot)
    {
        g_slotVk[slot].store(VkFromName(kDefaultKeyNames[slot]), std::memory_order_relaxed);
    }

    if (!CreateMainWindow())
    {
        MessageBoxW(nullptr, L"Could not create the window.", kAppTitle, MB_ICONERROR);
        ReleaseImages();
        GdiplusShutdown(gdiplusToken);
        return 1;
    }
    UpdateBorders();

    LoadKeymapAtStartup();
    g_compositeDirty = true;

    g_hookReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_hookThread = CreateThread(nullptr, 0, HookThreadProc, nullptr, 0, nullptr);
    if (!g_hookThread || !g_hookReady || WaitForSingleObject(g_hookReady, 3000) != WAIT_OBJECT_0 ||
        !g_hook)
    {
        std::wstring message = Tr(L"键盘监听安装失败（错误码 ",
                                  L"Could not install the keyboard hook (error ");
        message += std::to_wstring(GetLastError());
        message += Tr(L"）。可能是安全软件拦截了全局键盘钩子。",
                      L"). A security tool may be blocking global keyboard hooks.");
        ShowMessage(message, MB_ICONERROR);
        DestroyWindow(g_hwnd);
        Cleanup();
        GdiplusShutdown(gdiplusToken);
        return 1;
    }

    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);

    MSG message = {};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    Cleanup();
    GdiplusShutdown(gdiplusToken);
    return (int)message.wParam;
}
