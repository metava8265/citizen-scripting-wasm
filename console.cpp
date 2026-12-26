#include <windows.h>
#include <algorithm>
#include <ctype.h>
#include <deque>
#include <float.h>
#include <math.h>
#include <string>
#include <string_view>
#include <vector>
#include <imgui.h>
#include <imgui_internal.h>

extern "C" {
#include "core.h"
}

namespace {

struct Run {
        u32 from = 0;
        ImU32 colour = 0;
};

struct Spot {
        size_t line = 0;
        size_t at = 0;
};

struct Line {
        std::string text;
        std::vector<Run> runs;
};

enum class Unit { Character, Word, Whole };

struct LineView {
        std::deque<Line> lines;
        std::vector<size_t> shown;
        std::string filter;
        size_t trimmed = 0;
        int follow = 0;
        bool grew = false;
        bool released = false;
        bool dragging = false;
        bool panned = false;
        bool autoScroll = true;
        std::string picked;
        Spot anchor, caret, pivotFrom, pivotTo;
        Unit unit = Unit::Character;
};

struct Command {
        const char *name;
        const char *help;
};

const Command COMMANDS[] = {
        { "notify", "notify <text> - show a notification" },
        { "restart", "restart <resource> - load a resource again from its folder in resources" },
        { "help", "help - the commands this console takes" },
        { "history", "history - the last 10 lines typed" },
        { "clear", "clear - empty the console" },
        { "quit", "quit - close the game" },
};

SRWLOCK console_lock = SRWLOCK_INIT;
LineView console_view;
char console_input[512];
char console_filter[128];
std::vector<std::string> console_history;
int console_history_at = -1;
bool console_focus_input;
std::vector<std::string> console_printed;

std::string console_lower(std::string_view text)
{
        std::string lowered(text);
        for (char &c : lowered) {
                c = (char)tolower((unsigned char)c);
        }
        return lowered;
}

float console_width(const char *begin, const char *end)
{
        return ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0.0f, begin, end).x;
}

bool console_before(const Spot &a, const Spot &b)
{
        return a.line < b.line || (a.line == b.line && a.at < b.at);
}

size_t console_next(const std::string &line, size_t at)
{
        if (at >= line.size()) {
                return line.size();
        }
        at++;
        while (at < line.size() && ((unsigned char)line[at] & 0xC0) == 0x80) {
                at++;
        }
        return at;
}

size_t console_offset(const std::string &line, float x, bool nearest)
{
        float left = 0.0f;
        for (size_t at = 0; at < line.size();) {
                size_t next = console_next(line, at);
                float width = console_width(line.data() + at, line.data() + next);
                if (x < left + (nearest ? width * 0.5f : width)) {
                        return at;
                }
                left += width;
                at = next;
        }
        return line.size();
}

int console_kind(char c)
{
        unsigned char byte = (unsigned char)c;
        if (byte == ' ' || byte == '\t') {
                return 0;
        }
        return isalnum(byte) || byte == '_' || byte >= 0x80 ? 1 : 2;
}

float console_row(const ImVec2 &origin, float step, float y)
{
        return (y - origin.y + ImGui::GetStyle().ItemSpacing.y * 0.5f) / step;
}

void console_scroll(const ImRect &inner, float step)
{
        ImGuiIO &io = ImGui::GetIO();
        float pace = io.DeltaTime * 10.0f;
        ImVec2 mouse = io.MousePos;
        if (mouse.y < inner.Min.y) {
                ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - (inner.Min.y - mouse.y + step) * pace));
        } else if (mouse.y > inner.Max.y) {
                ImGui::SetScrollY(std::min(ImGui::GetScrollMaxY(), ImGui::GetScrollY() + (mouse.y - inner.Max.y + step) * pace));
        }
        if (mouse.x < inner.Min.x) {
                ImGui::SetScrollX(std::max(0.0f, ImGui::GetScrollX() - (inner.Min.x - mouse.x + step) * pace));
        } else if (mouse.x > inner.Max.x) {
                ImGui::SetScrollX(std::min(ImGui::GetScrollMaxX(), ImGui::GetScrollX() + (mouse.x - inner.Max.x + step) * pace));
        }
}

void console_add(LineView &view, std::string text, ImU32 colour)
{
        if (text.size() > 4096) {
                size_t cut = 4096;
                while (cut > 0 && ((unsigned char)text[cut] & 0xC0) == 0x80) {
                        cut--;
                }
                text.resize(cut);
                text += "...";
        }
        std::vector<Run> runs;
        if (colour) {
                runs.push_back(Run{ 0, colour });
        }
        view.lines.push_back({ std::move(text), std::move(runs) });
        view.grew = true;
        if (view.lines.size() <= 10000) {
                return;
        }
        size_t drop = view.lines.size() - 10000;
        view.lines.erase(view.lines.begin(), view.lines.begin() + (ptrdiff_t)drop);
        view.trimmed += drop;
        for (Spot *spot : { &view.anchor, &view.caret, &view.pivotFrom, &view.pivotTo }) {
                *spot = spot->line >= drop ? Spot{ spot->line - drop, spot->at } : Spot();
        }
}

void console_append(const std::string &line)
{
        bool stamped = line.size() > 13 && line[2] == ':' && line[12] == ' ';
        ImU32 colour = stamped && line.compare(13, 6, "ERROR ") == 0 ? IM_COL32(240, 100, 100, 255) : stamped && line.compare(13, 5, "WARN ") == 0 ? IM_COL32(235, 195, 90, 255) : 0;
        size_t start = 0;
        while (start <= line.size()) {
                size_t end = line.find('\n', start);
                console_add(console_view, line.substr(start, end == std::string::npos ? std::string::npos : end - start), colour);
                if (end == std::string::npos) {
                        break;
                }
                start = end + 1;
        }
}

bool console_shows(const LineView &view, const Line &line)
{
        return view.filter.empty() || console_lower(line.text).find(view.filter) != std::string::npos;
}

bool console_selected(const LineView &view)
{
        return !view.lines.empty() && (view.anchor.line != view.caret.line || view.anchor.at != view.caret.at);
}

void console_ordered(const LineView &view, Spot &from, Spot &to)
{
        from = view.anchor;
        to = view.caret;
        if (console_before(to, from)) {
                std::swap(from, to);
        }
}

std::string console_text(const LineView &view, const Spot &from, const Spot &to)
{
        std::string text;
        bool first = true;
        for (size_t i = from.line; i <= to.line && i < view.lines.size(); i++) {
                if (!console_shows(view, view.lines[i])) {
                        continue;
                }
                const std::string &line = view.lines[i].text;
                size_t begin = i == from.line ? std::min(from.at, line.size()) : 0;
                size_t end = i == to.line ? std::min(to.at, line.size()) : line.size();
                if (!first) {
                        text.append("\r\n");
                }
                first = false;
                if (end > begin) {
                        text.append(line, begin, end - begin);
                }
        }
        return text;
}

void console_copy_selection(const LineView &view)
{
        Spot from, to;
        console_ordered(view, from, to);
        ImGui::SetClipboardText(console_text(view, from, to).c_str());
}

void console_select_all(LineView &view)
{
        if (view.shown.empty()) {
                return;
        }
        view.anchor = { view.shown.front(), 0 };
        view.caret = { view.shown.back(), view.lines[view.shown.back()].text.size() };
        view.dragging = false;
}

void console_around(const LineView &view, const Spot &spot, Spot &from, Spot &to)
{
        const std::string &line = view.lines[spot.line].text;
        from = to = spot;
        if (view.unit == Unit::Whole) {
                from.at = 0;
                to.at = line.size();
                return;
        }
        if (view.unit != Unit::Word || line.empty()) {
                return;
        }
        size_t at = std::min(spot.at, line.size() - 1);
        int kind = console_kind(line[at]);
        from.at = at;
        while (from.at > 0 && console_kind(line[from.at - 1]) == kind) {
                from.at--;
        }
        to.at = at + 1;
        while (to.at < line.size() && console_kind(line[to.at]) == kind) {
                to.at++;
        }
}

Spot console_hit(const LineView &view, const ImVec2 &origin, float step, const ImVec2 &mouse, bool nearest)
{
        float row = console_row(origin, step, mouse.y);
        if (row < 0.0f || view.shown.empty()) {
                return view.shown.empty() ? Spot() : Spot{ view.shown.front(), 0 };
        }
        if (row >= (float)view.shown.size()) {
                return { view.shown.back(), view.lines[view.shown.back()].text.size() };
        }
        size_t line = view.shown[(size_t)row];
        return { line, console_offset(view.lines[line].text, mouse.x - origin.x, nearest) };
}

void console_pick(LineView &view, const ImVec2 &origin, float step)
{
        ImGuiIO &io = ImGui::GetIO();
        const ImRect &inner = ImGui::GetCurrentWindow()->InnerRect;
        if (!view.shown.empty() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && inner.Contains(io.MousePos)) {
                int clicks = ImGui::GetMouseClickedCount(ImGuiMouseButton_Left);
                view.unit = clicks >= 3 ? Unit::Whole : clicks == 2 ? Unit::Word : Unit::Character;
                Spot spot = console_hit(view, origin, step, io.MousePos, view.unit == Unit::Character);
                if (view.unit == Unit::Character) {
                        if (!io.KeyShift) {
                                view.anchor = spot;
                        }
                        view.caret = spot;
                } else {
                        console_around(view, spot, view.pivotFrom, view.pivotTo);
                        view.anchor = view.pivotFrom;
                        view.caret = view.pivotTo;
                }
                view.dragging = true;
        }
        if (!view.dragging) {
                return;
        }
        if (view.shown.empty() || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                view.dragging = false;
                view.released = true;
                return;
        }
        console_scroll(inner, step);
        Spot spot = console_hit(view, origin, step, io.MousePos, view.unit == Unit::Character);
        if (view.unit == Unit::Character) {
                view.caret = spot;
                return;
        }
        Spot from, to;
        console_around(view, spot, from, to);
        if (console_before(from, view.pivotFrom)) {
                view.anchor = view.pivotTo;
                view.caret = from;
        } else {
                view.anchor = view.pivotFrom;
                view.caret = console_before(view.pivotTo, to) ? to : view.pivotTo;
        }
}

void console_highlight(const Line &line, size_t index, const Spot &from, const Spot &to)
{
        const std::string &text = line.text;
        ImVec2 at = ImGui::GetCursorScreenPos();
        size_t begin = index == from.line ? std::min(from.at, text.size()) : 0;
        size_t end = index == to.line ? std::min(to.at, text.size()) : text.size();
        float left = at.x + console_width(text.data(), text.data() + begin);
        float right = at.x + console_width(text.data(), text.data() + end);
        if (index < to.line) {
                right += console_width(" ", NULL);
        }
        if (right <= left) {
                return;
        }
        float half = ImGui::GetStyle().ItemSpacing.y * 0.5f;
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(left, at.y - half), ImVec2(right, at.y + ImGui::GetTextLineHeight() + half), ImGui::GetColorU32(ImGuiCol_TextSelectedBg));
}

void console_draw_line(const Line &line)
{
        const std::string &text = line.text;
        if (line.runs.empty()) {
                ImGui::TextUnformatted(text.data(), text.data() + text.size());
                return;
        }
        for (size_t i = 0; i < line.runs.size(); i++) {
                size_t begin = std::min((size_t)line.runs[i].from, text.size());
                size_t end = i + 1 < line.runs.size() ? std::min((size_t)line.runs[i + 1].from, text.size()) : text.size();
                if (i > 0) {
                        ImGui::SameLine(0.0f, 0.0f);
                }
                ImU32 colour = line.runs[i].colour;
                if (colour) {
                        ImGui::PushStyleColor(ImGuiCol_Text, colour);
                }
                ImGui::TextUnformatted(text.data() + begin, text.data() + std::max(begin, end));
                if (colour) {
                        ImGui::PopStyleColor();
                }
        }
}

void console_show(LineView &view, float leave)
{
        if (ImGui::BeginChild("##console-scroll", ImVec2(0.0f, -leave), ImGuiChildFlags_None)) {
                view.shown.clear();
                for (size_t i = 0; i < view.lines.size(); i++) {
                        if (console_shows(view, view.lines[i])) {
                                view.shown.push_back(i);
                        }
                }
                if (view.grew && !view.dragging && view.autoScroll && view.follow < 2) {
                        view.follow = 2;
                }
                view.grew = false;
                float step = ImGui::GetTextLineHeightWithSpacing();
                if (view.trimmed && view.follow == 0) {
                        ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - (float)view.trimmed * step));
                }
                view.trimmed = 0;
                ImGuiIO &io = ImGui::GetIO();
                ImVec2 origin = ImGui::GetCursorScreenPos();
                console_pick(view, origin, step);
                bool selected = console_selected(view);
                Spot from, to;
                console_ordered(view, from, to);
                ImGuiListClipper clipper;
                clipper.Begin((int)view.shown.size(), step);
                while (clipper.Step()) {
                        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++) {
                                size_t i = view.shown[(size_t)row];
                                const Line &line = view.lines[i];
                                if (selected && i >= from.line && i <= to.line) {
                                        console_highlight(line, i, from, to);
                                }
                                console_draw_line(line);
                        }
                }
                clipper.End();
                if (view.panned || ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
                        for (ImGuiMouseButton button : { ImGuiMouseButton_Right, ImGuiMouseButton_Middle }) {
                                if (!ImGui::IsMouseDragging(button, 3.0f)) {
                                        continue;
                                }
                                view.panned = true;
                                ImGui::SetScrollX(std::clamp(ImGui::GetScrollX() - io.MouseDelta.x, 0.0f, ImGui::GetScrollMaxX()));
                                ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() - io.MouseDelta.y, 0.0f, ImGui::GetScrollMaxY()));
                        }
                }
                bool menu = !(view.panned && ImGui::IsMouseReleased(ImGuiMouseButton_Right));
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
                        view.panned = false;
                }
                if (menu && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem | ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
                        float row = console_row(origin, step, io.MousePos.y);
                        view.picked = row >= 0.0f && row < (float)view.shown.size() ? view.lines[view.shown[(size_t)row]].text : std::string();
                }
                if (menu && ImGui::BeginPopupContextWindow("##copy")) {
                        if (console_selected(view) && ImGui::MenuItem("Copy selection", "Ctrl+C")) {
                                console_copy_selection(view);
                        }
                        if (!view.picked.empty() && ImGui::MenuItem("Copy line")) {
                                ImGui::SetClipboardText(view.picked.c_str());
                        }
                        if (ImGui::MenuItem("Copy all") && !view.lines.empty()) {
                                ImGui::SetClipboardText(console_text(view, Spot(), { view.lines.size() - 1, view.lines.back().text.size() }).c_str());
                        }
                        if (ImGui::MenuItem("Select all", "Ctrl+A")) {
                                console_select_all(view);
                        }
                        ImGui::EndPopup();
                }
                if (view.follow > 0) {
                        ImGui::SetScrollHereY(1.0f);
                        view.follow--;
                }
        }
        ImGui::EndChild();
}

void console_complete(ImGuiInputTextCallbackData *data)
{
        std::string typed(data->Buf, (size_t)data->BufTextLen);
        if (typed.empty() || typed.find_first_of(" \t") != std::string::npos) {
                return;
        }
        std::string word = console_lower(typed);
        std::vector<std::string> matches;
        for (const Command &command : COMMANDS) {
                if (std::string_view(command.name).starts_with(word)) {
                        matches.push_back(command.name);
                }
        }
        if (matches.empty()) {
                console_printed.push_back("No match for \"" + typed + "\"!");
                return;
        }
        std::string common = matches[0];
        for (const std::string &match : matches) {
                size_t same = 0;
                while (same < common.size() && same < match.size() && common[same] == match[same]) {
                        same++;
                }
                common.resize(same);
        }
        std::string completed = common + (matches.size() == 1 ? " " : "");
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, completed.c_str());
        if (matches.size() > 1) {
                console_printed.push_back("Possible matches:");
                for (const std::string &match : matches) {
                        console_printed.push_back("- " + match);
                }
        }
}

int console_input_callback(ImGuiInputTextCallbackData *data)
{
        if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
                console_complete(data);
                return 0;
        }
        if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory || console_history.empty()) {
                return 0;
        }
        int count = (int)console_history.size();
        if (data->EventKey == ImGuiKey_UpArrow) {
                console_history_at = console_history_at < 0 ? count - 1 : std::max(0, console_history_at - 1);
        } else if (data->EventKey == ImGuiKey_DownArrow && console_history_at >= 0) {
                console_history_at = console_history_at + 1 >= count ? -1 : console_history_at + 1;
        }
        data->DeleteChars(0, data->BufTextLen);
        if (console_history_at >= 0) {
                data->InsertChars(0, console_history[(size_t)console_history_at].c_str());
        }
        return 0;
}

void console_open_log(void)
{
        wchar_t command[552];
        _snwprintf(command, sizeof command / sizeof *command, L"notepad.exe \"%ls\\scripthook.log\"", client_folder);
        STARTUPINFOW startup = {};
        startup.cb = sizeof startup;
        PROCESS_INFORMATION process = {};
        if (!CreateProcessW(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
                console_printed.push_back("The log didn't open (error " + std::to_string(GetLastError()) + ")");
                return;
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
}

void console_submit(void)
{
        std::string line(console_input);
        console_input[0] = 0;
        size_t first = line.find_first_not_of(" \t");
        size_t last = line.find_last_not_of(" \t");
        line = first == std::string::npos ? std::string() : line.substr(first, last - first + 1);
        console_history_at = -1;
        if (line.empty()) {
                return;
        }
        std::string lowered = console_lower(line);
        std::erase_if(console_history, [&lowered](const std::string &earlier) { return console_lower(earlier) == lowered; });
        console_history.push_back(line);
        if (console_history.size() > 64) {
                console_history.erase(console_history.begin());
        }
        size_t space = line.find_first_of(" \t");
        std::string name = console_lower(line.substr(0, space));
        std::string rest = space == std::string::npos ? std::string() : line.substr(line.find_first_not_of(" \t", space));
        if (name == "clear") {
                console_view.lines.clear();
                console_view.trimmed = 0;
                console_view.picked.clear();
                console_view.anchor = console_view.caret = Spot();
                console_view.dragging = false;
                console_view.grew = false;
                return;
        }
        console_printed.push_back("> " + line);
        console_view.follow = 2;
        if (name == "history") {
                for (int i = std::max(0, (int)console_history.size() - 10); i < (int)console_history.size(); i++) {
                        char row[16];
                        snprintf(row, sizeof row, "%3d: ", i);
                        console_printed.push_back(row + console_history[(size_t)i]);
                }
                return;
        }
        if (name == "help") {
                for (const Command &command : COMMANDS) {
                        console_printed.push_back(command.help);
                }
                return;
        }
        if (name == "restart") {
                if (rest.empty()) {
                        console_printed.push_back("restart takes the name of a folder in resources, e.g. restart hooktest");
                } else if (!client_restart_request(rest.c_str())) {
                        console_printed.push_back("restart: 8 restarts are already waiting for the next game frame");
                }
                return;
        }
        if (name == "quit") {
                overlay_quit();
                return;
        }
        if (name == "notify") {
                if (rest.empty()) {
                        console_printed.push_back("notify takes the text to show, e.g. notify Vehicle spawned");
                        return;
                }
                overlay_notify(rest.data(), rest.size());
                return;
        }
        console_printed.push_back("Unknown command \"" + name + "\", help lists the commands this console takes");
}

}

extern "C" void console_log(const char *line, size_t size)
{
        while (size && (line[size - 1] == '\n' || line[size - 1] == '\r')) {
                size--;
        }
        AcquireSRWLockExclusive(&console_lock);
        console_append(std::string(line, size));
        ReleaseSRWLockExclusive(&console_lock);
}

extern "C" bool console_draw(ImFont *face, float pixels, bool released, bool let_go, bool opened)
{
        ImGuiIO &io = ImGui::GetIO();
        bool open = true;
        AcquireSRWLockExclusive(&console_lock);
        if (opened || (!released && let_go)) {
                console_focus_input = true;
                console_view.follow = 2;
        }
        if (released && let_go) {
                ImGui::SetWindowFocus(NULL);
                io.ClearInputKeys();
                io.ClearInputMouse();
        }
        ImGui::PushFont(face, pixels / ImGui::GetStyle().FontScaleMain);
        ImVec4 back(0.05f, 0.05f, 0.06f, released ? 0.35f : 0.85f);
        float scale = ImGui::GetStyle().FontScaleMain;
        ImGui::SetNextWindowPos(ImVec2(60.0f * scale, 60.0f * scale), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(600.0f * scale, 320.0f * scale), ImGuiCond_FirstUseEver);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, back);
        ImGui::PushStyleColor(ImGuiCol_TitleBg, back);
        ImGui::PushStyleColor(ImGuiCol_TitleBgActive, back);
        ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, back);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        if (ImGui::Begin("gtaviscripthook", NULL, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                std::string lowered = console_lower(console_filter);
                if (lowered != console_view.filter) {
                        console_view.filter = std::move(lowered);
                        if (console_view.autoScroll) {
                                console_view.follow = 2;
                        }
                }
                console_show(console_view, ImGui::GetFrameHeightWithSpacing());
                if (released) {
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextDisabled("The game has the keyboard and mouse.");
                } else {
                        bool was = console_view.released;
                        console_view.released = false;
                        if (was) {
                                console_focus_input = true;
                        }
                        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.12f, 0.12f, 0.14f, 1.0f));
                        const ImGuiStyle &style = ImGui::GetStyle();
                        float window = ImGui::GetContentRegionAvail().x;
                        float filter_width = floorf(window * 0.15f);
                        float tools = filter_width + ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Auto scroll").x + ImGui::CalcTextSize("Open log").x + style.FramePadding.x * 2.0f + style.ItemSpacing.x * 3.0f;
                        ImGui::SetNextItemWidth(-tools);
                        if (console_focus_input || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Left))) {
                                ImGui::SetKeyboardFocusHere();
                                console_focus_input = false;
                        }
                        if (ImGui::InputText("##input", console_input, sizeof console_input, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCompletion, console_input_callback)) {
                                console_submit();
                                console_focus_input = true;
                        }
                        ImGuiInputTextState *state = ImGui::GetInputTextState(ImGui::GetItemID());
                        bool input_selected = ImGui::IsItemActive() && state && state->HasSelection();
                        ImGui::SameLine();
                        ImGui::SetNextItemWidth(filter_width);
                        ImGui::InputTextWithHint("##filter", "Filter", console_filter, sizeof console_filter);
                        ImGui::SameLine();
                        if (ImGui::Checkbox("Auto scroll", &console_view.autoScroll) && console_view.autoScroll) {
                                console_view.follow = 2;
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("Open log")) {
                                console_open_log();
                        }
                        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_C) && console_selected(console_view) && !input_selected) {
                                console_copy_selection(console_view);
                        }
                        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_A) && !console_input[0]) {
                                console_select_all(console_view);
                        }
                        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                                if (console_selected(console_view)) {
                                        console_view.anchor = console_view.caret;
                                        console_view.dragging = false;
                                } else {
                                        open = false;
                                }
                        }
                        ImGui::PopStyleColor();
                }
        }
        ImGui::End();
        ImGui::PopStyleColor(6);
        ImGui::PopStyleVar(4);
        ImGui::PopFont();
        std::vector<std::string> printed = std::move(console_printed);
        console_printed.clear();
        ReleaseSRWLockExclusive(&console_lock);
        for (const std::string &line : printed) {
                client_log(LOG_INFO, "%s", line.c_str());
        }
        return open;
}
