#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""How the Windows display helper runs the airport reader: airport() of native/avionics/a380x_xpkit_host_win.cpp itself, on any
system, between invented Windows calls. The reader's last words come just before its end, after the helper looked into the pipe."""
from pathlib import Path
import subprocess
import tempfile
import unittest

SOURCE = (Path(__file__).resolve().parents[1] / 'native/avionics/a380x_xpkit_host_win.cpp').read_text(encoding='utf-8')
WINDOWS = r'''
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>
typedef void *HANDLE; typedef unsigned long DWORD; typedef int BOOL; typedef long LPARAM;
enum { TRUE = 1, HANDLE_FLAG_INHERIT = 1, STARTF_USESTDHANDLES = 1, CREATE_NO_WINDOW = 1, WAIT_TIMEOUT = 258, WM_APP = 1 };
struct SECURITY_ATTRIBUTES { DWORD size; void *descriptor; BOOL inherit; };
struct STARTUPINFOW { DWORD cb, dwFlags; HANDLE hStdOutput, hStdError; };
struct PROCESS_INFORMATION { HANDLE hProcess, hThread; };
struct XpJson {
    std::string text;
    bool is_null() const { return text.empty(); }
    bool contains(const char *word) const { return text.find(word) != std::string::npos; }
    static XpJson parse(const std::string &s) { if (s.empty() || s.back() != '}') throw std::runtime_error("not whole"); return {s}; }
};
struct View {}; struct AirportResult { View *view; int request; XpJson data; std::string problem; };
static struct { template<class F> void emplace_back(F run) { run(); } } workers;
static std::wstring plugin = L"C:\\X-Plane 12\\win_x64", assets = plugin + L"\\xp-kit", simulator = L"C:\\X-Plane 12\\", command_line;
static std::mutex airport_mutex; static std::map<std::string, XpJson> airports;
static bool closing; static HANDLE message_window; static double now;
static std::vector<std::string> coming; static std::string inside; static size_t next; static bool hangs, killed;   /* the reader */
static double seconds() { return now; }
static std::wstring wide(const std::string &s) { return {s.begin(), s.end()}; }
static BOOL CreatePipe(HANDLE *, HANDLE *, SECURITY_ATTRIBUTES *, DWORD) { return 1; }
static BOOL SetHandleInformation(HANDLE, DWORD, DWORD) { return 1; }
static BOOL CloseHandle(HANDLE) { return 1; }
static BOOL CreateProcessW(const wchar_t *, wchar_t *line, void *, void *, BOOL, DWORD, void *, void *, STARTUPINFOW *, PROCESS_INFORMATION *) { command_line = line; next = 0; return 1; }
static BOOL PeekNamedPipe(HANDLE, void *, DWORD, DWORD *, DWORD *pending, DWORD *) { *pending = inside.size(); return 1; }
static BOOL ReadFile(HANDLE, void *to, DWORD most, DWORD *count, void *) { *count = std::min<DWORD>(most, inside.size()); memcpy(to, inside.data(), *count); inside.erase(0, *count); return 1; }
static DWORD WaitForSingleObject(HANDLE, DWORD ms) {   /* one piece comes in each wait; with the last one the reader has ended */
    now += ms / 1000.;
    if (next < coming.size()) inside += coming[next++];
    return hangs || next < coming.size() ? WAIT_TIMEOUT : 0;
}
static BOOL TerminateProcess(HANDLE, DWORD) { killed = true; return 1; }
static BOOL GetExitCodeProcess(HANDLE, DWORD *status) { *status = killed; return 1; }
static BOOL PostMessageW(HANDLE, int, int, LPARAM result) {
    auto *r = (AirportResult *)result;
    printf("%d %zu %s\n", r->request, r->data.text.size(), r->problem.empty() ? r->data.text.substr(0, 60).c_str() : r->problem.c_str());
    return 0;
}
'''
MAIN = r'''
int main(int argc, char **argv) {   /* asked twice for the same airport, as by the two NDs; pieces of the reader's answer, "x5000" for so many letters */
    for (int i = 1; i < argc; ++i) coming.push_back(argv[i][0] == 'x' ? std::string(atoi(argv[i] + 1), 'x') : argv[i]);
    hangs = argc < 2;
    for (int i = 1; i < 3; ++i) { killed = false; inside.clear(); airport(nullptr, i, "EDDF"); }
    printf("%zu %.0f %ls\n", airports.size(), now, command_line.c_str());
}
'''


class WindowsAirportReader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.program = Path(cls.folder.name) / 'reader'
        function = SOURCE[SOURCE.index('static std::wstring quote('):SOURCE.index('static LRESULT CALLBACK window_proc(')]
        subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-x', 'c++', '-', '-o', cls.program],
                       input=(WINDOWS + function + MAIN).encode(), check=True)

    def said(self, *pieces):
        return subprocess.run([self.program, *pieces], capture_output=True, check=True, text=True).stdout.split('\n')

    def test_the_last_words_of_the_reader_are_read(self):
        for size, *pieces in ((16, '{"catalogue": 1}'), (16, '{"catalogue"', ': 1}'), (20002, '{', 'x20000', '}'), (39002, '', '{', 'x9000', '', 'x30000', '}')):
            first, second, end, _ = self.said(*pieces)
            self.assertEqual((first.split()[:2], second.split()[:2]), (['1', str(size)], ['2', str(size)]), pieces)
            self.assertEqual(end.split()[0], '1', 'a map is kept')

    def test_a_no_is_not_kept(self):
        first, second, end, _ = self.said('{"problem": "runway: no runway in the scenery"}')
        self.assertEqual((first, second), tuple(f'{n} 47 {{"problem": "runway: no runway in the scenery"}}' for n in (1, 2)))
        self.assertEqual(end.split()[0], '0')

    def test_a_reader_that_hangs_ends_after_a_minute(self):
        first, second, end, _ = self.said()
        self.assertEqual((first, second), tuple(f'{n} 0 Airport reader failed or exceeded its limit' for n in (1, 2)))
        self.assertEqual(end.split()[:2], ['0', '120'])

    def test_folders_with_blanks(self):
        self.assertIn(r'"C:\X-Plane 12\win_x64\python\python.exe" -B "C:\X-Plane 12\win_x64\xp-kit\airport_worker.py" "C:\X-Plane 12\\" "EDDF"',
                      self.said('{}')[2])


if __name__ == '__main__':
    unittest.main()
