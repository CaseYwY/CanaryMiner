"""Exercise native Settings and Dashboard in a Linux PTY or a Windows ConPTY.

Pass the built or installed CLI path, followed by native_language_conpty on Windows.
Pass --supervisor with the optional synthetic Dashboard fixture binary.
Pass --rejecting-preferences-helper with the optional typed save-refusal fixture.
Use --manual-reference-settings for the offline price reference workflow.
Use --market-readiness for the read-only public feed contract.
Use --electricity-settings for the session-energy and local tariff workflow.
Use --tariff-declaration-settings --tariff-example PATH for the combined tariff declaration workflow.
Use --whole-meter-comparison --tariff-example PATH for offline whole-meter comparisons.
Use --energy-authorization-settings for the persistence authorization workflow.
The test uses private configuration and state without any external market or energy providers.
"""

import argparse
import errno
import json
import os
from pathlib import Path
import queue
import re
import shutil
import signal
import subprocess
import tempfile
import threading
import time
import unicodedata


EN_SETTINGS = "CanaryMiner / Settings"
EN_LANGUAGE = "Language / format requests"
ZH_SETTINGS = "CanaryMiner / 设置"
ZH_LANGUAGE = "语言 / 格式设置"
ZH_CURRENT = "本次会话界面语言：zh-Hans"
ZH_REVIEW = "审阅语言设置"
EN_SAVED = "Language settings saved. Read on next startup."
ZH_SAVED = "语言设置已保存。下次启动时读取。"
ZH_DASHBOARD_HARDWARE = "硬件"
ZH_DASHBOARD_DETAILS = "最近错误："
ZH_DASHBOARD_LOG = "矿工输出（已脱敏）"
ZH_DASHBOARD_SETTINGS = "[S] 设置"
ZH_DASHBOARD_QUIT = "[Q] 停止"
ZH_PRESENTATION_SAVED = "显示更改已生效"
ZH_GAME = "游戏 / 已保存默认值"
ZH_GAME_REVIEW = "仅审阅 game-preferences.json"
ZH_GAME_SAVED = "已保存游戏默认值"
ZH_GAME_LEAVE = "未保存的游戏默认值"
EN_GAME = "Games / saved defaults"
EN_RUNTIME = "CanaryMiner / Runtime controls"
ZH_RUNTIME = "运行控制"
ZH_RUNTIME_REVIEW = "仅审阅 runtime-preferences.json"
ZH_RUNTIME_END = "[运行设置审阅结束]"
ZH_RUNTIME_SAVED = "已保存运行默认值。"
ZH_RUNTIME_ECONOMY_SAVED = "已保存经济模式请求。"
ZH_RUNTIME_LEAVE = "未保存的运行默认值"
ZH_RUNTIME_WAIT = "配置的主机等待："
ZH_RUNTIME_HISTORY = "配置的历史采集："
ZH_RUNTIME_ECONOMY = "经济模式请求"
EN_MANUAL = "Manual/offline market"
ZH_MANUAL = "手工／离线行情"
EN_MARKET_READINESS = "Public feed readiness [Enter]"
ZH_MARKET_READINESS = "公开行情源就绪状态"
ZH_MANUAL_REVIEW = "仅审阅 manual-market-preferences.json"
ZH_MANUAL_END = "[手工参考审阅结束]"
ZH_MANUAL_LEAVE = "未保存的离线行情设置"
ZH_MANUAL_PRL = "PRL 价格（USDT/PRL）"
ZH_MANUAL_PRL_UTC = "PRL 参考 UTC 秒"
ZH_MANUAL_DISPLAY = "手动或离线价格参考"
MANUAL_FIXED_UTC = 1700000001
MANUAL_FIXED_ISO = "2023-11-14T22:13:21Z"
EN_ELECTRICITY = "Electricity/energy"
ZH_ELECTRICITY = "电费／能耗"
ZH_ELECTRICITY_REVIEW = "仅审阅 electricity-preferences.json"
ZH_ELECTRICITY_END = "[电费审阅结束]"
ZH_ELECTRICITY_WAIT = "滚至末尾后保存。"
ZH_ELECTRICITY_SAVED = "已保存。供下次明确启动时使用。"
ZH_ELECTRICITY_DASHBOARD = "会话 GPU 板卡耗电量与申报电费参考"
EN_TARIFF_DECLARATION = "Combined tariff / declared opening"
ZH_TARIFF_DECLARATION = "组合费率／声明期初状态"
EN_TARIFF_COMPARISON = "Whole-meter comparison | HYPOTHETICAL"
ZH_TARIFF_COMPARISON = "整表电价比较｜假设情景"
ZH_TARIFF_REVIEW = "仅审阅 tariff-declaration.json"
ZH_TARIFF_END = "[电价申报审阅结束]"
ZH_TARIFF_SUBMIT = "[Enter/F2] 保存声明"
ZH_TARIFF_SAVED = "仅保存离线声明及期初状态（ONLY）"
EN_AUTHORIZATION = "Energy persistence / independent authorization"
ZH_AUTHORIZATION = "能耗持久化／独立授权"
ZH_AUTHORIZATION_OFF = "持久保存板卡能耗历史：关闭"
ZH_AUTHORIZATION_ON = "持久保存板卡能耗历史：开启"
ZH_AUTHORIZATION_FROZEN = "当前采集：冻结的活动计划"
ZH_AUTHORIZATION_INACTIVE = "当前采集：未活动"
ZH_AUTHORIZATION_END = "[授权审阅结束]"
ZH_AUTHORIZATION_SUBMIT = "[Enter] 提交"
ZH_AUTHORIZATION_ACKNOWLEDGE = "[Space] 确认"
ZH_AUTHORIZATION_SAVED = "已 CONFIRMED 保存"
AUTHORIZATION_UUID = "GPU-aaaaaaaa-0000-0000-0000-000000000001"
AUTHORIZATION_OTHER_UUID = "GPU-bbbbbbbb-0000-0000-0000-000000000002"
EN_POOL = "Pools / TLS declarations"
ZH_POOL = "矿池 / TLS 声明"
ZH_POOL_REVIEW = "仅审阅 pool-security-preferences.json"
ZH_POOL_SAVED = "已保存矿池默认值"
ZH_POOL_LEAVE = "未保存的矿池声明"
ZH_POOL_CONSENT_OFF = "off（需要明确短语）"
ZH_POOL_CONSENT_ON = "YES（Enter 撤销）"
ZH_POOL_PRINTABLE_ASCII = "输入仅支持可打印的 ASCII 字符"
ZH_TLS_MIGRATION = "严格 TLS 迁移审阅"
HK_HOST = "prl-hk.kryptex.network"
HK_TCP = f"stratum+tcp://{HK_HOST}:7048"
HK_TLS = f"stratum+ssl://{HK_HOST}:8048"
DONATION_LINK = "https://github.com/CaseYwY/CanaryMiner#developer-donation"
DASHBOARD_LOG_LINE = "GPU 0: Accepted +1 / Error"
UNICODE_DEVICE = "显卡测试一二三四五六"
RIGHT = b"\x1b[C"
LEFT = b"\x1b[D"
UP = b"\x1b[A"
DOWN = b"\x1b[B"
BACK_TAB = b"\x1b[Z"
PAGE_UP = b"\x1b[5~"
PAGE_DOWN = b"\x1b[6~"
F2 = b"\x1bOQ"
ESCAPE = b"\x1b"
FRAME_START = b"\x1b[H"
FRAME_END = b"\x1b[K\x1b[J"
CONTROL = re.compile(rb"\x1b\[[0-?]*[ -/]*[@-~]")
TIMEOUT = 8


class LinuxPty:
    def __init__(self, command, columns, rows, env, cwd):
        import pty

        self.master, slave = pty.openpty()
        try:
            self.resize(columns, rows, slave)
            self.process = subprocess.Popen(command, env=env, cwd=cwd, stdin=slave, stdout=slave,
                                            stderr=slave, start_new_session=True)
        except BaseException:
            os.close(self.master)
            raise
        finally:
            os.close(slave)
        self.raw = bytearray()
        self.frame = b""
        self.offset = 0
        self.eof = False

    def resize(self, columns, rows, fd=None):
        import fcntl
        import struct
        import termios

        fcntl.ioctl(self.master if fd is None else fd, termios.TIOCSWINSZ,
                    struct.pack("HHHH", rows, columns, 0, 0))

    def close(self):
        if self.process.poll() is None:
            try:
                os.killpg(self.process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        try:
            self.process.wait(timeout=3)
        finally:
            os.close(self.master)

    def send(self, keys):
        assert os.write(self.master, keys) == len(keys)

    def read(self):
        import select

        if self.eof or not select.select([self.master], [], [], 0.05)[0]:
            return
        try:
            data = os.read(self.master, 65536)
        except OSError as exc:
            if exc.errno != errno.EIO:
                raise
            data = b""  # Linux PTYs report EIO when the final slave handle closes.
        self.eof = not data
        self.raw.extend(data)

    def screen(self):
        self.read()
        end = self.raw.rfind(FRAME_END, self.offset)
        if end != -1:
            start = self.raw.rfind(FRAME_START, self.offset, end)
            assert start != -1, "settings frame has no cursor home"
            self.frame = bytes(self.raw[start + len(FRAME_START):end])
            self.offset = end + len(FRAME_END)
        return CONTROL.sub(b"", self.frame)

    def finish(self):
        deadline = time.monotonic() + TIMEOUT
        while not self.eof and time.monotonic() < deadline:
            self.read()
        assert self.eof, "PTY remained open after Q"
        assert self.process.wait(timeout=3) == 0
        return bytes(self.raw)


class WindowsConPty:
    def __init__(self, driver, command, columns, rows, env, cwd):
        self.process = subprocess.Popen([driver, str(columns), str(rows), *command], env=env, cwd=cwd,
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.responses = queue.Queue()
        self.raw = bytearray()
        self.reader = threading.Thread(target=self.read_responses, daemon=True)
        self.reader.start()
        try:
            assert self.receive() == b"READY", "test ConPTY did not start"
        except BaseException:
            self.close()
            raise

    def read_responses(self):
        try:
            for response in self.process.stdout:
                self.responses.put(response.rstrip(b"\r\n"))
        finally:
            self.responses.put(None)

    def receive(self):
        try:
            response = self.responses.get(timeout=TIMEOUT)
        except queue.Empty:
            raise AssertionError("test ConPTY response timed out") from None
        assert response is not None, f"ConPTY driver closed early ({self.process.poll()})"
        return response

    def request(self, command):
        self.process.stdin.write(command + b"\n")
        self.process.stdin.flush()
        return self.receive()

    def close(self):
        self.process.stdin.close()
        try:
            self.process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait(timeout=3)
        self.reader.join(timeout=3)
        self.process.stdout.close()

    def send(self, keys):
        assert self.request(b"key " + keys.hex().encode("ascii")) == b"SENT"

    def screen(self):
        kind, contents, stream = self.request(b"screen").split(b" ", 2)
        assert kind == b"SCREEN", kind
        self.raw.extend(bytes.fromhex(stream.decode("ascii")))
        return bytes.fromhex(contents.decode("ascii"))

    def finish(self):
        kind, code, stream = self.request(b"finish").split(b" ", 2)
        self.raw.extend(bytes.fromhex(stream.decode("ascii")))
        assert (kind, code) == (b"DONE", b"0"), (kind, code)
        assert self.process.wait(timeout=3) == 0
        return bytes(self.raw)


class Session:
    def __init__(self, cli, driver, config, flags=(), columns=100, rows=36, locale="C.UTF-8", supervisor=None,
                 command=None):
        self.supervised = supervisor is not None
        if command is None:
            if self.supervised:
                command = [supervisor, "--native-language-dashboard-test", "state", *flags]
            else:
                command = [cli, "settings", "--config", config, "--no-market", "--no-energy", *flags]
        environment = dict(os.environ, NO_COLOR="1", TERM="xterm-256color", LC_ALL=locale)
        options = (command, columns, rows, environment, config.parent)
        self.terminal = WindowsConPty(driver, *options) if driver else LinuxPty(*options)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.terminal.close()

    def send(self, keys):
        self.terminal.send(keys)

    def until(self, *labels, missing=(), changed_from=None, join_rows=False):
        deadline = time.monotonic() + TIMEOUT
        while True:
            screen = self.terminal.screen().decode("utf-8")
            visible = "".join(line.strip() for line in screen.splitlines()) if join_rows else screen
            if (screen != changed_from and all(label in visible for label in labels)
                    and all(label not in visible for label in missing)):
                assert "\ufffd" not in screen, repr(screen)
                return screen
            if self.terminal.process.poll() is not None or time.monotonic() >= deadline:
                lines = [line.rstrip() for line in screen.splitlines() if line.strip()]
                raise AssertionError(f"Expected terminal labels {labels!r} without {missing!r}, found {lines!r}")
            time.sleep(0.02)

    def open_language(self, *labels, chinese=False):
        self.until(ZH_SETTINGS if chinese else EN_SETTINGS)
        self.send(RIGHT * 7 + b"\t\r")
        heading = (ZH_LANGUAGE, ZH_CURRENT) if chinese else (EN_LANGUAGE,)
        self.until(*heading, *labels)

    def quit(self, *, ascii_only=False, chinese_ui=True):
        self.send(b"q")
        raw = self.terminal.finish()
        text = raw.decode("utf-8")
        assert "\ufffd" not in text, "replacement character on the terminal's UTF-8 output"
        footer = b"stopped: 1 GPU(s)" if self.supervised else b"Settings closed. No mining was started."
        assert footer in raw
        if ascii_only:
            assert raw.isascii(), f"non-ASCII output in fallback session: {text!r}"
        elif chinese_ui:
            assert any(label in text for label in (ZH_CURRENT, ZH_SETTINGS, ZH_DASHBOARD_SETTINGS)), (
                "expected real UTF-8 output from the native UI"
            )


def assert_fits(screen, columns, rows):
    lines = [line.rstrip() for line in screen.splitlines() if line.strip()]
    assert len(lines) < rows, f"terminal frame fills the final row: {lines!r}"
    for line in lines:
        cells = sum(0 if unicodedata.combining(char) else
                    2 if unicodedata.east_asian_width(char) in ("W", "F") else 1 for char in line)
        assert cells < columns, f"terminal line uses {cells} cells: {line!r}"


def make_config(directory):
    directory.mkdir()
    state = directory / "state"
    state.mkdir()
    path = directory / "config.json"
    path.write_text(json.dumps({"schema_version": 1, "state_dir": str(state)}), encoding="utf-8")
    return path, state / "language-preferences.json"


def check_presentation(cli, driver, root, saved_language):
    config, language = make_config(root / "presentation settings")
    language.write_bytes(saved_language)
    ui = language.parent / "ui-preferences.json"
    original_config = config.read_bytes()
    display_edits = b"\t" + (b" " + DOWN) * 3 + b" "
    details_edits = (b" " + DOWN) * 4 + b" "
    log_edits = (b" " + DOWN) * 6 + b" "

    with Session(cli, driver, config) as session:
        session.until(ZH_SETTINGS, "< 显示 >", "显示刷新 < 500 ms >", "终端颜色 [x]", "近期事件 [x]",
                      "显示捐助链接 [ ]", "显示刷新不会改变采样", "NO_COLOR")
        session.send(display_edits)
        session.until("> 显示捐助链接 [x]")

        # Move left across Log and Details to Privacy, then edit the adjacent groups in order.
        session.send(LEFT * 3)
        session.until("< 隐私 >", "> 隐藏 worker 标签 [ ]", "它不会匿名化日志、API 和文件。")
        session.send(b" " + RIGHT)
        session.until("< 详情 >", "> 详情页 [x]", "设备标识 [x]", "矿池状态 [x]", "重启次数 [x]",
                      "最近错误 [x]", "主界面的安全/状态始终可见。")
        session.send(details_edits + RIGHT)
        session.until("< 日志 >", "> 日志页 [x]", "级别 < 全部 >", "包含未分类 [x]", "显示记录数 < 200 >",
                      "显示观察时间 [ ]", "时间格式 < UTC HH:MM:SS >", "跟随新输出 [x]",
                      "原始日志级别：未分类", "关闭仅冻结此视图，不停止数据采集。")
        session.send(log_edits)
        session.until("> 跟随新输出 [ ]")

        session.send(b"v")
        session.until("[Enter/F2] 保存", "显示刷新：500 ms -> 1000 ms", "终端颜色：开启 -> 关闭",
                      "近期事件：开启 -> 关闭", "隐藏 worker 标签：关闭 -> 开启", "显示捐助链接: 关闭 -> 开启",
                      "详情页：开启 -> 关闭", "日志页：开启 -> 关闭", "详情设备标识：开启 -> 关闭",
                      "详情矿池状态：开启 -> 关闭", "详情重启次数：开启 -> 关闭", "详情错误：开启 -> 关闭",
                      "未分类日志：开启 -> 关闭", "日志时间戳：关闭 -> 开启", "ISO UTC 时间：关闭 -> 开启",
                      "日志跟随：开启 -> 关闭", "日志级别：全部 -> 警告/错误", "日志记录数：200 -> 25",
                      missing=("Display refresh:", "以下变更明细使用英文"))
        assert not ui.exists(), "entering Review wrote the display draft"
        session.send(b"\r")
        session.until(ZH_SETTINGS, ZH_PRESENTATION_SAVED, "> 跟随新输出 [ ]")
        session.quit()

    saved_ui = ui.read_bytes()
    assert json.loads(saved_ui) == {
        "schema_version": 2, "refresh_ms": 1000, "show_events": False, "hide_worker": True, "color": False,
        "show_donation_link": True, "details_enabled": False, "details_identity": False, "details_pool": False,
        "details_restarts": False, "details_errors": False, "log_enabled": False, "log_severity": 1,
        "log_unclassified": False, "log_rows": 25, "log_timestamps": True, "log_iso_time": True,
        "log_follow": False,
    }

    # The same saved draft is editable through the ordinary English fallback.
    with Session(cli, driver, config, ("--ascii-ui",)) as session:
        session.until(EN_SETTINGS, "1000 ms >", "Donation link [x]", missing=(ZH_SETTINGS,))
        session.send(LEFT + b"\t" + DOWN + b" v")
        session.until("Log level: warnings/errors -> errors", missing=("日志级别",))
        assert ui.read_bytes() == saved_ui
        session.quit(ascii_only=True)

    assert config.read_bytes() == original_config
    assert language.read_bytes() == saved_language
    for name in ("runtime-preferences.json", "pool-security-preferences.json"):
        assert not (language.parent / name).exists(), f"display settings touched {name}"

    narrow_config, narrow_language = make_config(root / "narrow presentation settings")
    narrow_language.write_bytes(saved_language)
    columns, rows = 40, 13
    with Session(cli, driver, narrow_config, columns=columns, rows=rows) as session:
        assert_fits(session.until(ZH_SETTINGS, "显示刷新 < 500 ms >"), columns, rows)
        session.send(display_edits)
        assert_fits(session.until("> 显示捐助链接 [x]"), columns, rows)
        session.send(b"v")
        assert_fits(session.until("[Enter/F2] 保存", "显示刷新：500 ms -> 1000 ms"), columns, rows)
        session.send(PAGE_DOWN)
        assert_fits(session.until("[Enter/F2] 保存", "终端颜色：开启 -> 关闭", missing=("显示刷新：",)), columns, rows)
        session.send(PAGE_UP)
        assert_fits(session.until("[Enter/F2] 保存", "显示刷新：500 ms -> 1000 ms"), columns, rows)
        session.send(ESCAPE)
        session.until("> 显示捐助链接 [x]")
        session.send(ESCAPE)
        session.until("未保存的更改", "[D]")
        session.send(b"d")
        session.terminal.finish()

    columns, rows = 28, 12
    review_labels = (
        "显示刷新", "终端颜色", "近期事件", "隐藏 worker 标签", "显示捐助链接", "详情页", "日志页", "详情设备标识",
        "详情矿池状态", "详情重启次数", "详情错误", "未分类日志", "日志时间戳", "ISO UTC 时间", "日志跟随",
        "日志级别", "日志记录数",
    )
    with Session(cli, driver, narrow_config, columns=columns, rows=rows) as session:
        session.until(ZH_SETTINGS, "< 显示 >")
        session.send(display_edits + LEFT * 3 + b" " + RIGHT + details_edits + RIGHT + log_edits)
        session.until("> 跟随新输出 [ ]")
        session.send(b"v" + PAGE_DOWN)
        assert_fits(session.until("[Enter/F2] 保存", review_labels[1], missing=(review_labels[0],)), columns, rows)
        session.send(PAGE_UP)
        screen = session.until("[Enter/F2] 保存", review_labels[0])
        seen = set()
        for _ in review_labels:
            assert_fits(screen, columns, rows)
            seen.update(label for label in review_labels if label in screen)
            if review_labels[-1] in seen:
                break
            session.send(PAGE_DOWN)
            screen = session.until("[Enter/F2] 保存", changed_from=screen)
        assert seen == set(review_labels), f"review skipped: {set(review_labels) - seen}"
        session.quit()

    narrow_ui = narrow_language.parent / "ui-preferences.json"
    assert not narrow_ui.exists(), "leaving narrow review saved the display draft"
    columns, rows = 20, 12
    with Session(cli, driver, narrow_config, columns=columns, rows=rows) as session:
        session.until("< 显示 >")
        session.send(LEFT + b"\t" + DOWN * 5)
        assert_fits(session.until("> 时间格式", "UTC HH:MM:SS"), columns, rows)
        session.send(b" v")
        assert_fits(session.until("[Enter/F2] 保存", "ISO UTC", "关闭", "开启"), columns, rows)
        assert not narrow_ui.exists()
        session.send(b"\r")
        assert_fits(session.until("> 时间格式", "ISO UTC", "已保存。"), columns, rows)
        session.quit(chinese_ui=False)
    saved_narrow = json.loads(narrow_ui.read_bytes())
    assert saved_narrow["log_iso_time"] is True

    # An independent write after opening Review invalidates the original save receipt.
    with Session(cli, driver, narrow_config, columns=columns, rows=rows) as session:
        session.until("< 显示 >")
        session.send(LEFT + b"\t" + DOWN * 5 + b" v")
        session.until("[Enter/F2] 保存", "ISO UTC", "开启", "关闭")
        external = json.dumps(dict(saved_narrow, refresh_ms=250)).encode("utf-8")
        narrow_ui.write_bytes(external)
        session.send(b"\r")
        conflict = ("保存未确认。", "请放大窗口以检查。", "[Q]", "[Esc]")
        hidden = ("已保存。", "[Enter/F2]", "ISO UTC")
        assert_fits(session.until(*conflict, missing=hidden), columns, rows)
        assert narrow_ui.read_bytes() == external
        session.send(b"\r")
        session.until(*conflict, missing=hidden)
        session.send(ESCAPE)
        session.terminal.finish()
    assert narrow_ui.read_bytes() == external
    assert narrow_language.read_bytes() == saved_language


def check_presentation_refusal(cli, driver, helper, root, saved_language):
    # The real executable discovers helpers alongside itself. Only this private copy uses the fixture.
    binaries = root / "rejecting preferences helper"
    binaries.mkdir()
    fixture_cli = binaries / cli.name
    shutil.copy2(cli, fixture_cli)
    shutil.copy2(helper, binaries / ("canary_preferences_worker.exe" if driver else "canary_preferences_worker"))
    for columns, rows, notice in ((100, 36, "显示设置保存被拒绝。草稿保留"), (20, 12, "保存被拒绝。")):
        config, language = make_config(root / f"refused preference save {columns}")
        language.write_bytes(saved_language)
        ui = language.parent / "ui-preferences.json"
        with Session(fixture_cli, driver, config, columns=columns, rows=rows) as session:
            session.until("< 显示 >", "500 ms")
            session.send(b"\t v")
            session.until("[Enter/F2] 保存", "500 ms", "1000 ms")
            session.send(b"\r")
            assert_fits(session.until("等待显示设置", "[Q]", "[Esc]"), columns, rows)
            assert not ui.exists()
            # Release after the parent displays the pending receipt state, independent of timing.
            (language.parent / "fixture-release-ui-save").touch()
            # The full notice may fit as several physical lines even in the narrow frame.
            assert_fits(session.until(notice, "[Enter/F2] 保存", "500 ms", "1000 ms",
                                      missing=("已保存。", "Preference operation refused"), join_rows=True), columns, rows)
            assert not ui.exists()
            session.send(ESCAPE)
            session.until("> 显示刷新", "1000 ms")
            session.quit(chinese_ui=columns > 20)
        assert not ui.exists()
        assert language.read_bytes() == saved_language


def open_game(session, *, chinese=True):
    session.until(ZH_SETTINGS if chinese else EN_SETTINGS)
    session.send(RIGHT * 5 + b"\t\r")
    session.until(ZH_GAME if chinese else EN_GAME)


def check_game_settings(cli, driver, root, saved_language):
    config, language = make_config(root / "game settings")
    language.write_bytes(saved_language)
    game = language.parent / "game-preferences.json"
    original_config = config.read_bytes()
    scope, other_scope = ("Windows 会话", "Linux 原生 UID") if driver else ("Linux 原生 UID", "Windows 会话")

    with Session(cli, driver, config) as session:
        open_game(session)
        session.until("没有活动会话", "模式：off", "目标：", "范围：" + scope, "轮询 ms：500",
                      "退出去抖 ms：2000", "最大时效 ms：2000", missing=("Games / saved defaults",))
        session.send(b" " + DOWN + b"\rnot/a/basename.exe\r")
        session.until("ASCII", "不是路径或模式", "[Ctrl+C]", missing=(ZH_GAME_REVIEW,))
        assert not game.exists()
        session.send(ESCAPE)
        session.until("模式：pause", "目标：", missing=("[Ctrl+C]",))
        session.send(b"\rQDLS.exe")
        session.until("目标：", "> QDLS.exe_", "[Ctrl+C]", missing=("[Q] 停止",))
        session.send(b"\r" + DOWN + b" ")
        session.until("目标：QDLS.exe", "范围：" + other_scope)
        for number, label in ((b"750", "轮询 ms"), (b"0", "退出去抖 ms"), (b"1500", "最大时效 ms")):
            session.send(DOWN + b"\r" + number + b"\r")
            session.until(f"{label}：{number.decode('ascii')}")

        session.send(b"v")
        session.until(ZH_GAME_REVIEW, "仅下次明确启动父进程生效。", "非 off 请求会拒绝启动。",
                      "模式：off -> pause", "QDLS.exe", f"{scope} -> {other_scope}", "轮询 ms：500 -> 750",
                      "退出去抖 ms：2000 -> 0", "最大时效 ms：2000 -> 1500", "没有活动会话。",
                      missing=("Review game-preferences.json only",))
        assert not game.exists(), "opening Games Review wrote the draft"
        session.send(b"\r")
        session.until(ZH_GAME, ZH_GAME_SAVED, "目标：QDLS.exe")
        session.quit()

    saved = game.read_bytes()
    assert json.loads(saved) == {
        "schema_version": 1, "mode": "pause", "target_executable": "QDLS.exe",
        "target_scope": "linux_native_uid_image" if driver else "windows_session_image",
        "poll_ms": 750, "exit_debounce_ms": 0, "maximum_detection_age_ms": 1500,
    }

    with Session(cli, driver, config) as session:
        open_game(session)
        session.send(DOWN + b"\rdiscard-fixture.exe\r")
        session.until("目标：discard-fixture.exe")
        session.send(ESCAPE)
        session.until(ZH_GAME_LEAVE, "[D]", "[Esc]")
        session.send(b"d")
        session.until(ZH_SETTINGS)
        session.quit()
    assert game.read_bytes() == saved

    with Session(cli, driver, config, ("--ascii-ui",)) as session:
        open_game(session, chinese=False)
        session.until("Target: QDLS.exe", missing=(ZH_GAME,))
        session.send(b"v")
        session.until("Review game-preferences.json only", "QDLS.exe")
        session.quit(ascii_only=True)
    assert game.read_bytes() == saved

    assert config.read_bytes() == original_config
    assert language.read_bytes() == saved_language
    for name in ("ui-preferences.json", "runtime-preferences.json", "accepted-history.sqlite3"):
        assert not (language.parent / name).exists(), f"game settings touched {name}"

    narrow_config, narrow_language = make_config(root / "long game target")
    narrow_language.write_bytes(saved_language)
    narrow_game = narrow_language.parent / "game-preferences.json"
    target = "".join(f"X{number:03}" for number in range(31)) + ".exe"
    assert len(target) == 128
    columns, rows = 40, 12
    with Session(cli, driver, narrow_config, columns=columns, rows=rows) as session:
        open_game(session)
        session.send(DOWN + b"\r" + target.encode("ascii"))
        assert_fits(session.until(target[-12:], "[Ctrl+C]", missing=("[Q] 停止",), join_rows=True), columns, rows)
        session.send(b"\rv")
        screen = session.until(ZH_GAME_REVIEW)
        seen = set()
        sections = {target[start:start + 8] for start in range(0, len(target), 8)}
        for _ in range(40):
            assert_fits(screen, columns, rows)
            visible = "".join(line.strip() for line in screen.splitlines())
            seen.update(section for section in sections if section in visible)
            if "End of game defaults" in screen or "游戏默认值结束" in screen:
                break
            session.send(DOWN)
            screen = session.until(changed_from=screen)
        else:
            raise AssertionError("narrow Game Review never reached its end marker")
        assert seen == sections, f"long Game target was lost in review: {sections - seen}"
        end = "End of game defaults" if "End of game defaults" in screen else "游戏默认值结束"
        session.send(PAGE_DOWN * 4 + PAGE_UP)
        assert_fits(session.until(ZH_GAME_REVIEW, missing=(end,), changed_from=screen), columns, rows)
        session.send(PAGE_DOWN)
        assert_fits(session.until(ZH_GAME_REVIEW, end), columns, rows)
        assert not narrow_game.exists()
        session.send(b"\r")
        session.until(ZH_GAME_SAVED, "目标：", missing=(ZH_GAME_REVIEW,))
        saved_long_target = narrow_game.read_bytes()
        assert json.loads(saved_long_target)["target_executable"] == target
        session.send(UP + b" " + DOWN + b"\rQDLS")
        session.until("> QDLS_", "[Ctrl+C]", missing=("[Q] 停止",))
        # The POSIX PTY has no controlling foreground process, so inject the actual signal.
        if driver:
            session.send(b"\x03")
        else:
            session.terminal.process.send_signal(signal.SIGINT)
        assert b"Settings closed. No mining was started." in session.terminal.finish()
    assert narrow_game.read_bytes() == saved_long_target, "Ctrl+C saved the game draft"
    assert narrow_language.read_bytes() == saved_language
    return saved


def check_game_conflict(cli, driver, root, saved_language, saved_game):
    for columns, rows in ((40, 12), (40, 15), (80, 24)):
        config, language = make_config(root / f"game conflict {columns}x{rows}")
        language.write_bytes(saved_language)
        game = language.parent / "game-preferences.json"
        game.write_bytes(saved_game)
        newer = json.dumps(dict(json.loads(saved_game), poll_ms=777)).encode("utf-8")
        with Session(cli, driver, config, columns=columns, rows=rows) as session:
            open_game(session)
            session.send(b" v")
            session.until(ZH_GAME_REVIEW, "模式：pause -> coexist")
            assert game.read_bytes() == saved_game
            game.write_bytes(newer)
            session.send(b"\r")
            if columns == 40:
                status = ("保存未确认。", "请放大窗口以检查。", "[Q]", "[Esc]")
                hidden = ("R Reveal", "I Inspect", "Enter Use", "schema_version", "QDLS.exe", ZH_GAME_SAVED)
                assert_fits(session.until(*status, missing=hidden), columns, rows)
                session.send(b"r")
                assert_fits(session.until(*status, missing=hidden), columns, rows)
            else:
                session.until("Preferences UNKNOWN - NOT Saved", "Private documents hidden", "I Inspect", "R Reveal",
                              missing=("schema_version", ZH_GAME_SAVED))
                session.send(b"r")
                status = ("Preferences UNKNOWN - NOT Saved", "PRIVATE local review", "Bytes 0 /", "schema_version")
                hidden = (ZH_GAME_SAVED,)
                session.until(*status, missing=hidden)
            session.send(b"\r")
            session.until(*status, missing=hidden)
            assert game.read_bytes() == newer
            session.send(ESCAPE)
            session.terminal.finish()
        assert game.read_bytes() == newer
        assert language.read_bytes() == saved_language


def check_dashboard_game_settings(cli, driver, supervisor, root, saved_language, saved_game):
    config, language = make_config(root / "dashboard game settings")
    language.write_bytes(saved_language)
    game = language.parent / "game-preferences.json"
    game.write_bytes(saved_game)
    with Session(cli, driver, config, columns=120, rows=42, supervisor=supervisor) as session:
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)
        session.send(b"s")
        open_game(session)
        frozen = "实际：off（冻结）"
        session.until(frozen, "模式：pause", "目标：QDLS.exe")
        session.send(b" v")
        session.until(ZH_GAME_REVIEW, "当前会话（冻结）：", "模式：pause -> coexist", "模式：off", "QDLS.exe")
        assert game.read_bytes() == saved_game
        session.send(b"\r")
        session.until(ZH_GAME, ZH_GAME_SAVED, frozen, "模式：coexist")
        session.send(ESCAPE)
        session.until(ZH_SETTINGS)
        session.send(ESCAPE)
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)
        session.quit()
    assert json.loads(game.read_bytes()) == dict(json.loads(saved_game), mode="coexist")
    assert language.read_bytes() == saved_language
    assert not (language.parent / "ui-preferences.json").exists()


def open_runtime(session, *, history=False, chinese=True):
    session.until(ZH_SETTINGS if chinese else EN_SETTINGS)
    session.send(RIGHT * (8 if history else 1) + b"\t" + (DOWN if history else b"") + b"\r")
    session.until(ZH_RUNTIME if chinese else EN_RUNTIME)


def make_runtime_fixture(directory, saved_language, configured=None):
    config, language = make_config(directory)
    language.write_bytes(saved_language)
    runtime = language.parent / "runtime-preferences.json"
    if configured is not None:
        runtime.write_bytes((json.dumps(dict(schema_version=1, **configured)) + "\n").encode("ascii"))
    return config, runtime


def check_runtime_controls(cli, driver, root, saved_language):
    config, runtime = make_runtime_fixture(root / "runtime controls and history", saved_language)
    state = runtime.parent
    history = state / "accepted-history.sqlite3"
    originals = {config: config.read_bytes(), state / "language-preferences.json": saved_language,
                 history: b"existing history fixture"}
    history.write_bytes(originals[history])

    with Session(cli, driver, config, columns=120, rows=42) as session:
        open_runtime(session)
        session.until(f"> {ZH_RUNTIME_WAIT}0 ms", f"{ZH_RUNTIME_HISTORY}开启",
                      f"{ZH_RUNTIME_ECONOMY} [关闭]", "没有活动挖矿会话", missing=(EN_RUNTIME,))
        range_error = "请输入 0 到 1000 ms 的整数"
        reedit = "按 Esc 重新编辑。"
        for keys, visible, error in ((b"qdls", "qdls", range_error), (b"1001", "1001", range_error),
                                     (b"1\t2", "12", reedit), ("31２".encode("utf-8"), "31", reedit),
                                     (b"00000", "00000", range_error)):
            session.send(b"\r" + keys + b"\r")
            session.until(f"> {visible}_", error, "[Ctrl+C]", missing=(ZH_RUNTIME_REVIEW,))
            assert not runtime.exists()
            session.send(ESCAPE)
            session.until(f"> {ZH_RUNTIME_WAIT}0 ms", missing=("[Ctrl+C]",))
        session.send(b"\r321\rv")
        session.until(ZH_RUNTIME_REVIEW, "主机等待：0 ms -> 321 ms", "下次明确启动", ZH_RUNTIME_END)
        assert not runtime.exists(), "opening Runtime Review saved the draft"
        session.send(b"\r")
        session.until(ZH_RUNTIME_SAVED, f"> {ZH_RUNTIME_WAIT}321 ms")
        session.quit()
    assert json.loads(runtime.read_bytes()) == {"schema_version": 1, "work_wait_ms": 321, "history_enabled": True}

    with Session(cli, driver, config, columns=120, rows=42) as session:
        open_runtime(session, history=True)
        session.until(f"> {ZH_RUNTIME_HISTORY}开启", f"{ZH_RUNTIME_WAIT}321 ms", f"{ZH_RUNTIME_ECONOMY} [关闭]")
        session.send(b" v")
        session.until(ZH_RUNTIME_REVIEW, "历史采集：开启 -> 关闭", ZH_RUNTIME_END)
        assert json.loads(runtime.read_bytes())["history_enabled"] is True
        session.send(b"\r")
        session.until(ZH_RUNTIME_SAVED, f"> {ZH_RUNTIME_HISTORY}关闭")
        session.send(UP + b"\r0\rv")
        session.until(ZH_RUNTIME_REVIEW, "主机等待：321 ms -> 0 ms", ZH_RUNTIME_END)
        assert json.loads(runtime.read_bytes())["work_wait_ms"] == 321
        session.send(b"\r")
        session.until(ZH_RUNTIME_SAVED, f"> {ZH_RUNTIME_WAIT}0 ms")
        default_off = runtime.read_bytes()
        assert json.loads(default_off) == {"schema_version": 1, "work_wait_ms": 0, "history_enabled": False}

        session.send(b"\t\t v")
        session.until(ZH_RUNTIME_REVIEW, f"{ZH_RUNTIME_ECONOMY}：关闭 -> 开启",
                      "启用需要合格的币价和电费数据", "--no-market", ZH_RUNTIME_END)
        assert runtime.read_bytes() == default_off
        session.send(b"\r")
        session.until(ZH_RUNTIME_ECONOMY_SAVED, f"> {ZH_RUNTIME_ECONOMY} [开启]", "--no-market")
        assert json.loads(runtime.read_bytes()) == dict(json.loads(default_off), economic_mode_requested=True)
        session.send(b" v")
        session.until(ZH_RUNTIME_REVIEW, f"{ZH_RUNTIME_ECONOMY}：开启 -> 关闭", ZH_RUNTIME_END)
        session.send(b"\r")
        session.until(ZH_RUNTIME_ECONOMY_SAVED, f"> {ZH_RUNTIME_ECONOMY} [关闭]")
        assert runtime.read_bytes() == default_off

        session.send(UP + b" ")
        session.until(f"> {ZH_RUNTIME_HISTORY}开启")
        session.send(ESCAPE)
        session.until(ZH_RUNTIME_LEAVE, "[D]", "[Esc]")
        session.send(b"d")
        session.until(ZH_SETTINGS)
        session.quit()
    assert runtime.read_bytes() == default_off

    with Session(cli, driver, config, ("--ascii-ui",), columns=120, rows=42) as session:
        open_runtime(session, history=True, chinese=False)
        session.until("Configured host wait: 0 ms", "> Configured history collection: off", "Economy req [off]")
        session.send(b"v")
        session.until("Review runtime-preferences.json only", "No changes.")
        session.quit(ascii_only=True)
    assert runtime.read_bytes() == default_off

    with Session(cli, driver, config, columns=120, rows=42) as session:
        session.until(ZH_SETTINGS)
        session.send(RIGHT * 3 + b"\t" + DOWN * 2)
        market_sections = (("Public ticker request", "Public tickers [off]"), ("Market refresh", "Latest"),
                           ("Economic market timing", "Lookback"), ("Market DNS", "System DNS"),
                           ("Pearl block subsidy", "Request [off]", "Maximum observation age 120 s"))
        for index, (title, *content) in enumerate(market_sections):
            session.send((DOWN if index else b"") + b"\r")
            screen = session.until("CanaryMiner / " + title, *content, missing=(ZH_RUNTIME,))
            assert screen.isascii(), f"Market section {title!r} entered the localized runtime renderer"
            session.send(ESCAPE)
            session.until(ZH_SETTINGS)
        session.quit()
    assert runtime.read_bytes() == default_off
    for path, expected in originals.items():
        assert path.read_bytes() == expected
    for name in ("ui-preferences.json", "game-preferences.json", "pool-security-preferences.json",
                 "manual-market-preferences.json"):
        assert not (state / name).exists(), f"runtime controls touched {name}"


def check_runtime_receipts(cli, driver, root, saved_language):
    config, runtime = make_runtime_fixture(root / "runtime conflict", saved_language,
                                           {"work_wait_ms": 125, "history_enabled": True})
    original = runtime.read_bytes()
    newer = b'{"schema_version":1,"work_wait_ms":333,"history_enabled":true}\n'
    columns, rows = 40, 12
    pending = "滚至末尾后保存。"
    save = "[Enter] 保存"
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_runtime(session)
        session.until("> 等待：125 ms")
        session.send(b"\r400\rv")
        screen = session.until(ZH_RUNTIME_REVIEW, pending, missing=(save, ZH_RUNTIME_END))
        assert_fits(screen, columns, rows)
        session.send(b"\r" + DOWN)
        screen = session.until(pending, changed_from=screen, missing=(save, ZH_RUNTIME_END))
        assert runtime.read_bytes() == original, "early Enter saved a partial Runtime Review"
        for _ in range(45):
            assert_fits(screen, columns, rows)
            if ZH_RUNTIME_END in screen:
                break
            session.send(PAGE_DOWN)
            screen = session.until(changed_from=screen)
        else:
            raise AssertionError("narrow Runtime Review never reached its end marker")
        assert save in screen and runtime.read_bytes() == original
        session.send(PAGE_UP + b"\r")
        session.until(pending, missing=(save, ZH_RUNTIME_END))
        assert runtime.read_bytes() == original, "moving away from the review end must disarm Save"
        session.send(PAGE_DOWN)
        session.until(ZH_RUNTIME_END, save)
        runtime.write_bytes(newer)
        session.send(b"\r")
        status = ("保存未确认。", "请放大窗口以检查。")
        hidden = ("I Inspect", "R Reveal", "schema_version", ZH_RUNTIME_SAVED)
        assert_fits(session.until(*status, missing=hidden), columns, rows)
        session.send(b"r\r")
        assert_fits(session.until(*status, missing=hidden), columns, rows)
        session.send(ESCAPE)
        session.terminal.finish()
    assert runtime.read_bytes() == newer

    config, runtime = make_runtime_fixture(root / "damaged runtime preferences", saved_language)
    malformed = b'{"schema_version":1,"work_wait_ms":"not a number"}\n'
    runtime.write_bytes(malformed)
    with Session(cli, driver, config, columns=120, rows=42) as session:
        session.until(ZH_SETTINGS)
        session.send(RIGHT + b"\t\r")
        session.until(ZH_SETTINGS, "无法读取运行设置。原有文件保留。",
                      missing=(ZH_RUNTIME_REVIEW, "not a number"))
        session.quit()
    assert runtime.read_bytes() == malformed


def check_dashboard_runtime(cli, driver, supervisor, root, saved_language):
    config, runtime = make_runtime_fixture(root / "dashboard runtime controls", saved_language,
                                           {"work_wait_ms": 125, "history_enabled": True})
    original = runtime.read_bytes()
    frozen = ("当前主机等待：0 ms（CLI 覆盖）", "当前历史：开启（启动默认值）")
    with Session(cli, driver, config, ("--fixture-runtime-controls",), columns=120, rows=42,
                 supervisor=supervisor) as session:
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)
        session.send(b"s")
        open_runtime(session, history=True)
        session.until(*frozen, f"{ZH_RUNTIME_WAIT}125 ms", f"> {ZH_RUNTIME_HISTORY}开启",
                      f"{ZH_RUNTIME_ECONOMY} [关闭]")
        session.send(b" " + UP + b"\r777\rv")
        session.until(ZH_RUNTIME_REVIEW, "主机等待：125 ms -> 777 ms", "历史采集：开启 -> 关闭", *frozen,
                      "等待 0 ms", "历史 关闭", ZH_RUNTIME_END)
        assert runtime.read_bytes() == original
        session.send(b"\r")
        session.until(ZH_RUNTIME_SAVED, *frozen, f"{ZH_RUNTIME_WAIT}777 ms", f"{ZH_RUNTIME_HISTORY}关闭")
        session.send(ESCAPE)
        session.until(ZH_SETTINGS)
        session.send(ESCAPE)
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)
        session.quit()
    assert json.loads(runtime.read_bytes()) == {"schema_version": 1, "work_wait_ms": 777, "history_enabled": False}


def runtime_settings(cli, driver=None, supervisor=None):
    saved_language = (json.dumps({
        "schema_version": 1, "language": "zh-Hans", "formatting_locale": "en", "digits": "latin",
        "text_order": "logical", "direction": "auto", "ambiguous_cells": 1, "emoji_cells": 2, "grouping": True,
    }) + "\n").encode("ascii")
    with tempfile.TemporaryDirectory(prefix="canary-native-runtime-") as directory:
        root = Path(directory)
        check_runtime_controls(cli, driver, root, saved_language)
        check_runtime_receipts(cli, driver, root, saved_language)
        if supervisor:
            check_dashboard_runtime(cli, driver, supervisor, root, saved_language)

    terminal = "Windows ConPTY" if driver else "Linux PTY"
    running = ", frozen running defaults" if supervisor else ""
    print(f"{terminal}: localized runtime controls/history, exact input, review, receipts, "
          f"economy default off, ASCII and Market isolation{running} passed")


def open_manual_reference(session, *, chinese=True, market_selected=False):
    if chinese:
        session.until("CanaryMiner /", "设置")
    else:
        session.until(EN_SETTINGS)
    if not market_selected:
        session.send(RIGHT * 3)
    entry = "手动/离线价格参考" if chinese else "Manual/offline price references"
    session.until(entry, join_rows=True)
    session.send(b"\t\r")
    session.until(ZH_MANUAL if chinese else EN_MANUAL, join_rows=True)


READINESS_FEEDS = (
    ("Gate PEARL_USDT", "Pearl 最新价格", "报价使用接收时间；成交显示最新事件时间和接收时间。",
     ("--allow-public-tickers", "--allow-public-trades")),
    ("Kraken USDTUSD", "最新美元汇率", "报价使用接收时间；成交显示最新事件时间和接收时间。",
     ("--allow-public-tickers", "--allow-public-trades")),
    ("MEXC PEARLUSDT", "Pearl 一小时分钟收盘价", "候选小时需要 Pearl 的 60 个分钟收盘价。",
     ("--allow-public-hour-only", "--allow-public-candles")),
    ("Coinbase USDT-USD", "美元汇率一小时分钟收盘价", "换算美元要求 60 个汇率收盘价全部与 Pearl 对齐。",
     ("--allow-public-hour-only", "--allow-public-candles")),
    ("Kraken USDTUSD", "美元汇率一小时备用来源",
     "仅用于已核实的 Coinbase 缺口，且 Pearl 数据必须完整。排除 Kraken 尚未最终确定的最后一行。",
     ("--kraken-fallback",)),
    ("Pearl Blockbook", "下一块的共识补贴", "检查链尖、索引中的链尖哈希，再次检查链尖。",
     ("--allow-public-reward",)),
)


def open_market_readiness(session, *, chinese=True):
    entry = ZH_MARKET_READINESS + " [Enter]" if chinese else EN_MARKET_READINESS
    session.until(ZH_SETTINGS if chinese else EN_SETTINGS)
    session.send(RIGHT * 3 + b"\t" + DOWN)
    session.until("> " + entry)
    session.send(b"\r")


def check_market_readiness_page(session, page, capability, columns, rows, *, suppressed):
    provider, role, eligibility, flags = READINESS_FEEDS[page - 1]
    missing = ("Public feeds",) if suppressed else ("Public feeds", "--no-market")
    terms = [f"{ZH_MARKET_READINESS} {page}/6", provider, role, capability, *flags]
    if suppressed:
        terms.append("--no-market")
    screen = session.until(*terms, missing=missing)
    assert_fits(screen, columns, rows)
    # Prose may wrap at word boundaries, but feed names, pairs and command-line flags are atomic.
    joined = "".join(screen.split())
    statements = [eligibility, "数据源使用与部署仍待审批。", "入账资格未验证。补贴需单独审查。"]
    if suppressed:
        statements.append("--no-market 禁用本次启动的行情")
    for statement in statements:
        assert "".join(statement.split()) in joined, (statement, screen)
    return screen


def check_market_readiness_scrolling(cli, driver, config):
    columns, rows = 30, 12
    title = f"{ZH_MARKET_READINESS} 5/6"
    provider, _, eligibility, flags = READINESS_FEEDS[4]
    sticky = (title, provider, "[PgUp/PgDn]", "[Esc]", "[Q]")
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_market_readiness(session)
        session.until(f"{ZH_MARKET_READINESS} 1/6", "Gate PEARL_USDT")
        session.send(LEFT * 2)
        first = session.until(*sticky)
        screens = [first]
        for _ in range(8):
            session.send(PAGE_DOWN)
            screen = session.until(*sticky, changed_from=screens[-1])
            screens.append(screen)
            if "补贴需单独审查。" in "".join(screen.split()):
                break
        else:
            raise AssertionError("scrolling never reached the readiness credit disclosure")
        for screen in screens:
            assert_fits(screen, columns, rows)
        for statement in (eligibility, "数据源使用与部署仍待审批。", "入账资格未验证。补贴需单独审查。"):
            assert any("".join(statement.split()) in "".join(screen.split()) for screen in screens), (
                statement, screens
            )
        for token in (*flags, "--no-market"):
            assert any(token in screen for screen in screens), (token, screens)
        session.send(PAGE_UP * (len(screens) - 1))
        session.until(first)
        session.send(PAGE_DOWN)
        session.until(*sticky, changed_from=first)
        session.send(RIGHT)
        session.until(f"{ZH_MARKET_READINESS} 6/6", "Pearl Blockbook")
        session.send(LEFT)
        session.until(first)
        session.quit()


def market_readiness(cli, driver, supervisor=None):
    version = subprocess.check_output([cli, "version"], timeout=TIMEOUT)
    available = b"public-https=opt-in" in version
    capability = "此版本包含 HTTPS 支持" if available else "此版本未包含 HTTPS 支持"
    legacy_capability = "HTTPS build on" if available else "HTTPS build off"
    saved_language = (json.dumps({
        "schema_version": 1, "language": "zh-Hans", "formatting_locale": "en", "digits": "latin",
        "text_order": "logical", "direction": "auto", "ambiguous_cells": 1, "emoji_cells": 2, "grouping": True,
    }) + "\n").encode("ascii")
    with tempfile.TemporaryDirectory(prefix="canary-native-readiness-") as directory:
        config, runtime = make_runtime_fixture(Path(directory) / "market readiness", saved_language,
                                               {"work_wait_ms": 37, "history_enabled": False})

        def local_state():
            return {path.relative_to(config.parent): path.read_bytes() if path.is_file() else None
                    for path in config.parent.rglob("*")}

        originals = local_state()
        assert runtime.relative_to(config.parent) in originals
        columns, rows = 80, 24
        # Startup leaves public sources unauthorized. Omitting --no-market tests the other notice state.
        command = [cli, "settings", "--config", config, "--no-energy"]
        with Session(cli, driver, config, columns=columns, rows=rows, command=command) as session:
            open_market_readiness(session)
            check_market_readiness_page(session, 1, capability, columns, rows, suppressed=False)
            for key, page in ((LEFT, 6), (b"\t", 1), (RIGHT, 2), (DOWN, 3), (b"\t", 4),
                              (RIGHT, 5), (DOWN, 6), (BACK_TAB, 5), (UP, 4)):
                session.send(key)
                check_market_readiness_page(session, page, capability, columns, rows, suppressed=False)
            session.send(b" \rv" + F2)
            session.send(BACK_TAB)
            check_market_readiness_page(session, 3, capability, columns, rows, suppressed=False)
            assert local_state() == originals, "opening or navigating readiness changed local files"
            session.send(ESCAPE)
            session.until(ZH_SETTINGS, "> " + ZH_MARKET_READINESS + " [Enter]", missing=("MEXC PEARLUSDT",))
            session.send(b"\r")
            check_market_readiness_page(session, 1, capability, columns, rows, suppressed=False)
            session.quit()
        assert local_state() == originals, "returning from readiness changed local files"

        columns, rows = 60, 12
        with Session(cli, driver, config, columns=columns, rows=rows) as session:
            open_market_readiness(session)
            for page in range(1, 7):
                if page != 1:
                    session.send(RIGHT)
                check_market_readiness_page(session, page, capability, columns, rows, suppressed=True)
            session.quit()
        assert local_state() == originals, "suppressed readiness changed local files"

        check_market_readiness_scrolling(cli, driver, config)
        assert local_state() == originals, "scrolling readiness changed local files"

        with Session(cli, driver, config, ("--ascii-ui",), columns=120, rows=30) as session:
            open_market_readiness(session, chinese=False)
            session.until("Public feeds 1/6", "Gate PEARL_USDT", "Latest Pearl price", legacy_capability,
                          "CLI: --no-market", "Provider use and deployment approvals pending.",
                          "Credits are unqualified. Subsidy review is separate.", missing=(ZH_MARKET_READINESS,))
            session.send(LEFT)
            session.until("Public feeds 6/6", "Pearl Blockbook", "Next block subsidy", "--allow-public-reward",
                          missing=(ZH_MARKET_READINESS,))
            session.quit(ascii_only=True)
        assert local_state() == originals, "ASCII readiness changed local files"

        if supervisor:
            columns, rows = 100, 36
            with Session(cli, driver, config, columns=columns, rows=rows, supervisor=supervisor) as session:
                session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)
                session.send(b"s")
                open_market_readiness(session)
                capability = "此版本未包含 HTTPS 支持"
                check_market_readiness_page(session, 1, capability, columns, rows, suppressed=True)
                session.send(LEFT)
                check_market_readiness_page(session, 6, capability, columns, rows, suppressed=True)
                session.send(ESCAPE)
                session.until(ZH_SETTINGS, "> " + ZH_MARKET_READINESS + " [Enter]")
                session.send(ESCAPE)
                session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)
                session.quit()
            assert local_state() == originals, "Dashboard readiness changed local files"

    terminal = "Windows ConPTY" if driver else "Linux PTY"
    print(f"{terminal}: localized public feed readiness, six roles, offline isolation, ASCII fallback passed")


def manual_preferences(**overrides):
    return dict({
        "schema_version": 1, "asset": "pearl-mainnet-native-prl", "token_quote": "USDT",
        "fx_base": "USDT", "fx_quote": "USD", "enabled": False, "fx_enabled": False,
        "prl_usdt": "", "prl_as_of_utc": 0, "usdt_usd": "", "fx_as_of_utc": 0, "confirmed_utc": 0,
        "validity_seconds": 3600, "max_fx_skew_seconds": 30,
    }, **overrides)


def make_manual_fixture(directory, saved_language, configured=None):
    config, runtime = make_runtime_fixture(directory, saved_language, {"work_wait_ms": 19, "history_enabled": True})
    language = runtime.parent / "language-preferences.json"
    preferences = runtime.parent / "manual-market-preferences.json"
    if configured is not None:
        preferences.write_bytes((" " + json.dumps(configured) + "\n").encode("ascii"))
    return config, preferences, {path: path.read_bytes() for path in (config, language, runtime)}


def assert_manual_isolated(preferences, protected):
    for path, contents in protected.items():
        assert path.read_bytes() == contents, f"manual references changed {path.name}"
    for name in ("ui-preferences.json", "game-preferences.json", "pool-security-preferences.json",
                 "electricity-preferences.json"):
        assert not (preferences.parent / name).exists(), f"manual references touched {name}"


def check_manual_controls(cli, driver, root, saved_language):
    config, preferences, protected = make_manual_fixture(root / "manual references and explicit UTC", saved_language)
    with Session(cli, driver, config, columns=120, rows=42) as session:
        open_manual_reference(session)
        session.until("> 启用显示：关闭", f"{ZH_MANUAL_PRL}：未提供", "--no-market", missing=(EN_MANUAL,))

        session.send(DOWN + b"n" + DOWN)
        session.until(f"> {ZH_MANUAL_PRL_UTC}：0", "UTC：未提供")
        session.send(UP + b"\rNqdls\r")
        session.until("> Nqdls_", "输入正十进制数", "[Ctrl+C]", missing=(ZH_MANUAL_REVIEW,))
        assert not preferences.exists()
        session.send(ESCAPE)
        session.until(f"> {ZH_MANUAL_PRL}：未提供", missing=("[Ctrl+C]",))
        session.send(b"\r1\t2\r")
        session.until("按 Esc 重新编辑", "[Ctrl+C]", missing=(ZH_MANUAL_REVIEW,))
        session.send(ESCAPE)
        session.until(f"> {ZH_MANUAL_PRL}：未提供", missing=("[Ctrl+C]",))
        session.send("\r2５\r".encode("utf-8"))
        session.until("按 Esc 重新编辑", "[Ctrl+C]", missing=(ZH_MANUAL_REVIEW,))
        session.send(ESCAPE)
        session.until(f"> {ZH_MANUAL_PRL}：未提供", missing=("[Ctrl+C]",))

        session.send(b"\r002.5000\rv")
        session.until(ZH_MANUAL_REVIEW, "未提供 -> 2.5", ZH_MANUAL_END, "[Enter] 保存")
        assert not preferences.exists()
        session.send(b"\r")
        session.until(f"> {ZH_MANUAL_PRL_UTC}：0", missing=(ZH_MANUAL_REVIEW, ZH_MANUAL_END))
        assert not preferences.exists(), "a PRL price without its reference UTC was committed"

        session.send(f"\r{MANUAL_FIXED_UTC}\r".encode("ascii"))
        session.until(str(MANUAL_FIXED_UTC), MANUAL_FIXED_ISO, "明确标记 NOW")
        session.send(DOWN + b" " + DOWN + b"\r0.8000\r" + DOWN)
        session.until("> FX 参考 UTC 秒：0")
        stamp_begin = int(time.time())
        session.send(b"n")
        session.until("已通过明确操作", "NOW", "> FX 参考 UTC 秒", missing=("FX 参考 UTC 秒：0",))
        stamp_end = int(time.time())
        session.send(DOWN + b"\r120\r" + DOWN + b"\r0\r" + DOWN + b" v")
        session.until(ZH_MANUAL_REVIEW, str(MANUAL_FIXED_UTC), MANUAL_FIXED_ISO, "未提供 -> 2.5",
                      "未提供 -> 0.8", "--no-market", "[Enter] 保存", ZH_MANUAL_END)
        assert not preferences.exists()
        session.send(b"\r")
        session.until("已保存；--no-market", "> 启用显示：开启", missing=(ZH_MANUAL_REVIEW,))
        confirmed = json.loads(preferences.read_bytes())
        assert stamp_begin <= confirmed["fx_as_of_utc"] <= stamp_end, confirmed
        assert confirmed["fx_as_of_utc"] <= confirmed["confirmed_utc"] <= int(time.time())
        assert confirmed == manual_preferences(
            enabled=True, fx_enabled=True, prl_usdt="2.5", prl_as_of_utc=MANUAL_FIXED_UTC, usdt_usd="0.8",
            fx_as_of_utc=confirmed["fx_as_of_utc"], confirmed_utc=confirmed["confirmed_utc"],
            validity_seconds=120, max_fx_skew_seconds=0,
        )

        session.send(UP * 2 + b"\r180\rv")
        session.until(ZH_MANUAL_REVIEW, "120 -> 180", "[Enter] 保存", ZH_MANUAL_END)
        assert json.loads(preferences.read_bytes()) == confirmed
        session.send(b"\r")
        session.until("已保存；--no-market", "> 有效期秒数：180", missing=(ZH_MANUAL_REVIEW,))
        saved = preferences.read_bytes()
        updated = json.loads(saved)
        assert updated == dict(confirmed, validity_seconds=180, confirmed_utc=updated["confirmed_utc"])
        assert updated["confirmed_utc"] >= confirmed["confirmed_utc"]
        assert_manual_isolated(preferences, protected)

        session.send(UP * 5 + b"\r\x08\rv")
        session.until(ZH_MANUAL_REVIEW, "2.5 -> 未提供", "[Enter] 保存", ZH_MANUAL_END)
        assert preferences.read_bytes() == saved
        session.send(ESCAPE)
        session.until(f"> {ZH_MANUAL_PRL}：未提供", missing=(ZH_MANUAL_REVIEW,))
        session.send(ESCAPE)
        session.until(ZH_MANUAL_LEAVE, "[D]", "[Esc]")
        session.send(b"d")
        session.until(ZH_SETTINGS)
        session.quit()
    assert preferences.read_bytes() == saved

    with Session(cli, driver, config, ("--ascii-ui",), columns=120, rows=42) as session:
        open_manual_reference(session, chinese=False)
        session.until("PRL price (USDT/PRL): 2.5", "Validity seconds: 180", "--no-market")
        session.send(b"v")
        session.until("Review manual-market-preferences.json only", "No value changes")
        session.quit(ascii_only=True)
    assert preferences.read_bytes() == saved
    assert_manual_isolated(preferences, protected)


def check_narrow_manual_review(cli, driver, root, saved_language):
    config, preferences, protected = make_manual_fixture(root / "narrow exact decimal and UTC", saved_language)
    price = "98765432109876543210.123456789012345678"
    columns, rows = 20, 12
    wait, save = "滚至末尾后保存。", "[Enter] 保存"
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_manual_reference(session)
        session.send(DOWN + b"\r" + price.encode("ascii"))
        editor = session.until(price + "_", join_rows=True)
        assert_fits(editor, columns, rows)
        session.send(f"\r\t\r{MANUAL_FIXED_UTC}\r".encode("ascii"))
        assert_fits(session.until(MANUAL_FIXED_ISO, str(MANUAL_FIXED_UTC), join_rows=True), columns, rows)
        session.send(b"v")
        screen = session.until(wait, missing=(save, ZH_MANUAL_END))
        assert_fits(screen, columns, rows)
        session.send(b"\r" + DOWN)
        advanced = session.until(wait, changed_from=screen, missing=(save, ZH_MANUAL_END))
        assert not preferences.exists(), "opening a partial review authorized an unreviewed save"

        required = {price, str(MANUAL_FIXED_UTC), MANUAL_FIXED_ISO}
        seen = set()
        for _ in range(120):
            assert_fits(screen, columns, rows)
            exact = "".join(screen.split())
            seen.update(value for value in required if value in exact)
            if ZH_MANUAL_END in screen:
                break
            if advanced is not None:
                screen, advanced = advanced, None
            else:
                session.send(PAGE_DOWN)
                screen = session.until(changed_from=screen)
        else:
            raise AssertionError("manual reference review never reached its end marker")
        assert seen == required, f"manual review did not reproduce exact input: {required - seen}"
        assert save in screen and not preferences.exists()
        session.send(PAGE_UP + b"\r")
        session.until(wait, missing=(save, ZH_MANUAL_END))
        assert not preferences.exists(), "moving away from the completed review did not disarm Save"
        session.send(PAGE_DOWN)
        session.until(save, ZH_MANUAL_END)
        session.send(b"\r")
        assert_fits(session.until("已保存", "--no-market", ZH_MANUAL, missing=(ZH_MANUAL_END,), join_rows=True),
                    columns, rows)
        session.quit(chinese_ui=False)  # the assertions above already checked UTF-8 anchors at this width
    persisted = json.loads(preferences.read_bytes())
    assert persisted == manual_preferences(prl_usdt=price, prl_as_of_utc=MANUAL_FIXED_UTC,
                                           confirmed_utc=persisted["confirmed_utc"])
    assert persisted["confirmed_utc"] > MANUAL_FIXED_UTC
    assert_manual_isolated(preferences, protected)


def check_manual_conflict(cli, driver, root, saved_language):
    initial = manual_preferences(prl_usdt="2.5", prl_as_of_utc=MANUAL_FIXED_UTC)
    config, preferences, protected = make_manual_fixture(root / "manual outer write conflict", saved_language, initial)
    replacement = (json.dumps(dict(initial, prl_usdt="3.25")) + "\n").encode("ascii")
    columns, rows = 40, 12
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_manual_reference(session)
        session.send(DOWN + b"\r4.75\rv")
        screen = session.until("滚至末尾后保存。", missing=("[Enter] 保存",))
        for _ in range(60):
            assert_fits(screen, columns, rows)
            if ZH_MANUAL_END in screen:
                break
            session.send(PAGE_DOWN)
            screen = session.until(changed_from=screen)
        else:
            raise AssertionError("manual conflict review never reached its end marker")
        assert "[Enter] 保存" in screen
        preferences.write_bytes(replacement)
        session.send(b"\r")
        status = ("保存未确认。", "请放大窗口以检查。")
        hidden = ("I Inspect", "R Reveal", "schema_version", "3.25", "已保存")
        assert_fits(session.until(*status, missing=hidden), columns, rows)
        session.send(b"r\r")
        assert_fits(session.until(*status, missing=hidden), columns, rows)
        assert preferences.read_bytes() == replacement
        session.send(ESCAPE)
        session.terminal.finish()
    assert preferences.read_bytes() == replacement
    assert_manual_isolated(preferences, protected)

    config, preferences, protected = make_manual_fixture(root / "manual damaged file", saved_language)
    damaged = b'{"schema_version":1,"prl_usdt":"private malformed fixture"}\n'
    preferences.write_bytes(damaged)
    with Session(cli, driver, config, columns=120, rows=42) as session:
        session.until(ZH_SETTINGS)
        session.send(RIGHT * 3 + b"\t\r")
        session.until(ZH_SETTINGS, "无法读取手工价格参考。原有文件保留。",
                      missing=(ZH_MANUAL_REVIEW, "private malformed fixture"))
        session.quit()
    assert preferences.read_bytes() == damaged
    assert_manual_isolated(preferences, protected)


def check_dashboard_manual_reference(cli, driver, supervisor, root, saved_language):
    now = int(time.time())
    initial = manual_preferences(enabled=True, prl_usdt="2.5", prl_as_of_utc=now, confirmed_utc=now)
    config, preferences, protected = make_manual_fixture(root / "manual running publication", saved_language, initial)
    original = preferences.read_bytes()
    showing = (ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS, ZH_MANUAL_DISPLAY)
    before, after = "2.50000000 USDT/PRL", "3.12500000 USDT/PRL"

    with Session(cli, driver, config, ("--fixture-manual-reference",), columns=120, rows=42,
                 supervisor=supervisor) as session:
        session.until(*showing, before, missing=(after,))
        session.send(b"s")
        open_manual_reference(session)
        session.send(DOWN + b"\r3.125\rv")
        session.until(ZH_MANUAL_REVIEW, "2.5 -> 3.125", "仅当前终端参考", ZH_MANUAL_END)
        assert preferences.read_bytes() == original
        session.send(ESCAPE)
        session.until(f"> {ZH_MANUAL_PRL}：3.125", missing=(ZH_MANUAL_REVIEW,))
        session.send(ESCAPE)
        session.until(ZH_MANUAL_LEAVE)
        session.send(b"d")
        session.until(ZH_SETTINGS)
        session.send(ESCAPE)
        session.until(*showing, before, missing=(after,))
        assert preferences.read_bytes() == original

        session.send(b"s")
        open_manual_reference(session, market_selected=True)
        session.send(DOWN + b"\r3.125\rv")
        session.until(ZH_MANUAL_REVIEW, "2.5 -> 3.125", ZH_MANUAL_END, "[Enter] 保存")
        session.send(b"\r")
        session.until("已保存。", f"> {ZH_MANUAL_PRL}：3.125", missing=(ZH_MANUAL_REVIEW,))
        session.send(ESCAPE)
        session.until(ZH_SETTINGS)
        session.send(ESCAPE)
        session.until(*showing, after, missing=(before,))
        session.quit()
    saved = json.loads(preferences.read_bytes())
    assert saved == dict(initial, prl_usdt="3.125", confirmed_utc=saved["confirmed_utc"])
    assert_manual_isolated(preferences, protected)

    with Session(cli, driver, config, ("--fixture-manual-reference-no-market",), columns=120, rows=42,
                 supervisor=supervisor) as session:
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS, missing=(ZH_MANUAL_DISPLAY, after))
        session.send(b"s")
        open_manual_reference(session)
        session.until(ZH_MANUAL, "--no-market")
        session.send(DOWN * 6 + b"\r900\rv")
        session.until(ZH_MANUAL_REVIEW, "--no-market", "3600 -> 900", "[Enter] 保存", ZH_MANUAL_END)
        session.send(b"\r")
        session.until("已保存；--no-market", "> 有效期秒数：900", missing=(ZH_MANUAL_REVIEW,))
        session.send(ESCAPE)
        session.until(ZH_SETTINGS)
        session.send(ESCAPE)
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS, missing=(ZH_MANUAL_DISPLAY, after))
        session.quit()
    updated = json.loads(preferences.read_bytes())
    assert updated == dict(saved, validity_seconds=900, confirmed_utc=updated["confirmed_utc"])
    assert_manual_isolated(preferences, protected)


def manual_reference_settings(cli, driver=None, supervisor=None):
    saved_language = (json.dumps({
        "schema_version": 1, "language": "zh-Hans", "formatting_locale": "en", "digits": "latin",
        "text_order": "logical", "direction": "auto", "ambiguous_cells": 1, "emoji_cells": 2, "grouping": True,
    }) + "\n").encode("ascii")
    with tempfile.TemporaryDirectory(prefix="canary-native-manual-") as directory:
        root = Path(directory)
        check_manual_controls(cli, driver, root, saved_language)
        check_narrow_manual_review(cli, driver, root, saved_language)
        check_manual_conflict(cli, driver, root, saved_language)
        if supervisor:
            check_dashboard_manual_reference(cli, driver, supervisor, root, saved_language)
    terminal = "Windows ConPTY" if driver else "Linux PTY"
    running = ", inert Dashboard publication" if supervisor else ""
    print(f"{terminal}: localized manual references, exact decimal and UTC, review, receipts, ASCII fallback{running} passed")


def electricity_preferences(**overrides):
    return dict({
        "schema_version": 1, "rule_model": "flat_energy_only", "measurement_basis": "gpu_board_proxy",
        "collect_energy": False, "show_energy": True, "tariff_enabled": False, "exclusions_acknowledged": False,
        "record_interval_ms": 1000, "maximum_gap_ms": 5000, "country": "", "region": "", "supplier": "",
        "product": "", "version": "", "currency": "", "rate_per_kwh": "", "clock": "utc", "fixed_offset_seconds": 0,
        "effective_from_utc": 0, "effective_through_utc": 0, "confirmed_utc": 0,
    }, **overrides)


def make_electricity_fixture(directory, saved_language, configured=None):
    config, runtime = make_runtime_fixture(directory, saved_language, {"work_wait_ms": 19, "history_enabled": False})
    state = runtime.parent
    preferences = state / "electricity-preferences.json"
    private = state / "manual-market-preferences.json"
    private.write_text(json.dumps(manual_preferences(prl_usdt="42", prl_as_of_utc=MANUAL_FIXED_UTC)),
                       encoding="ascii")
    if configured is not None:
        preferences.write_text(" " + json.dumps(configured) + "\n", encoding="ascii")
    protected = (config, state / "language-preferences.json", runtime, private)
    return config, preferences, {path: path.read_bytes() for path in protected}


def assert_electricity_isolated(preferences, protected):
    for path, contents in protected.items():
        assert path.read_bytes() == contents, f"electricity settings changed {path.name}"
    for name in ("tariff-declaration.json", "ui-preferences.json", "pool-security-preferences.json",
                 "accepted-history.sqlite3"):
        assert not (preferences.parent / name).exists(), f"electricity settings touched {name}"


def open_electricity(session, *, chinese=True, already_selected=False):
    if chinese:
        session.until("CanaryMiner /", "设置")
    else:
        session.until(EN_SETTINGS)
    if not already_selected:
        session.send(RIGHT * 2)
    session.until("会话显卡板卡能耗" if chinese else "Session board energy", join_rows=True)
    session.send(b"\t\r")
    session.until(ZH_ELECTRICITY if chinese else EN_ELECTRICITY, join_rows=True)


def check_electricity_fields(cli, driver, root, saved_language):
    config, preferences, protected = make_electricity_fixture(root / "all electricity fields", saved_language)
    horizon = int(time.time()) + 3600
    horizon_iso = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(horizon))
    with Session(cli, driver, config, columns=120, rows=50) as session:
        open_electricity(session)
        session.until("> 采集会话板卡能耗：关闭", "--no-energy", missing=(EN_ELECTRICITY, "[N]"))
        session.send(b"n " + DOWN + b" " + DOWN + b"\r499\r")
        session.until("500..60000", "> 499_", "[Ctrl+C]")
        session.send(ESCAPE)
        session.until("> 记录选取间隔 ms：1000", missing=("[Ctrl+C]",))
        session.send(b"\r750\r" + DOWN + b"\r6500\r" + DOWN + b" " + DOWN + b" ")
        for value in (b"fixture-country", b"fixture-region", b"fixture-supplier", b"fixture-plan", b"revision-1", b"USD"):
            session.send(DOWN + b"\r" + value + b"\r")
        session.send(DOWN + b"\rqdls\r")
        session.until("> qdls_", "零有效", "[Ctrl+C]")
        assert not preferences.exists()
        session.send(ESCAPE)
        session.until("> 每 kWh 固定费率：未提供")
        session.send(b"\r" + "１".encode("utf-8") + b"2.8\r")
        session.until("ASCII", "[Ctrl+C]", missing=(ZH_ELECTRICITY_REVIEW,))
        session.send(ESCAPE)
        session.until("> 每 kWh 固定费率：未提供")
        session.send(b"\r-000.125000\r" + DOWN + b" " + DOWN + b"\r-19801\r")
        session.until("> -19801_", "整分钟")
        session.send(ESCAPE)
        session.until("> 固定标准时偏移秒数：0")
        session.send(b"\r-19800\r" + DOWN)
        session.until("> 生效开始 UTC 秒：0", "[N]")
        before = int(time.time())
        session.send(b"N")
        session.until("已把生效开始标记为当前 UTC。")
        stamped = int(time.time())
        session.send(DOWN + b"N")
        session.until("> 生效结束 UTC 秒（不含端点）：0", missing=("[N]",))
        session.send(b"\r253402300800\r")
        session.until("> 253402300800_", "UTC 使用秒")
        session.send(ESCAPE)
        session.until("> 生效结束 UTC 秒（不含端点）：0", missing=("[Ctrl+C]",))
        session.send(f"\r{horizon}\rv".encode("ascii"))
        review = session.until(ZH_ELECTRICITY_REVIEW, ZH_ELECTRICITY_END, "[Enter] 保存")
        changes = (
            "采集会话板卡能耗：关闭 -> 开启", "显示能耗部分：开启 -> 关闭", "记录选取间隔 ms：1000 -> 750",
            "最大保持间隔 ms：5000 -> 6500", "使用声明的固定能耗费率：关闭 -> 开启",
            "已确认仅能耗模型的排除项：关闭 -> 开启", "国家／辖区：未提供 -> fixture-country",
            "地区／领土：未提供 -> fixture-region", "供应商：未提供 -> fixture-supplier",
            "产品／方案：未提供 -> fixture-plan", "生效版本键：未提供 -> revision-1", "货币标识：未提供 -> USD",
            "每 kWh 固定费率：未提供 -> -0.125", "报告时钟：明确 UTC -> 固定 STANDARD（无 DST）",
            "固定标准时偏移秒数：0 -> -19800", "生效开始 UTC 秒：0 -> ", f"生效结束 UTC 秒（不含端点）：0 -> {horizon}",
        )
        assert all(change in review for change in changes), [change for change in changes if change not in review]
        assert horizon_iso in review and "下次明确启动" in review and "--no-energy" in review
        assert "上次确认 UTC" in review and not preferences.exists()
        session.send(b"\r")
        session.until(ZH_ELECTRICITY_SAVED)
        saved = json.loads(preferences.read_bytes())
        assert before <= saved["effective_from_utc"] <= stamped
        assert saved["effective_from_utc"] <= saved["confirmed_utc"] <= int(time.time())
        assert saved == electricity_preferences(
            collect_energy=True, show_energy=False, record_interval_ms=750, maximum_gap_ms=6500, tariff_enabled=True,
            exclusions_acknowledged=True, country="fixture-country", region="fixture-region", supplier="fixture-supplier",
            product="fixture-plan", version="revision-1", currency="USD", rate_per_kwh="-0.125",
            clock="fixed_standard", fixed_offset_seconds=-19800, effective_from_utc=saved["effective_from_utc"],
            effective_through_utc=horizon, confirmed_utc=saved["confirmed_utc"],
        )
        original = preferences.read_bytes()

        session.send(UP * 4 + b"\r-000.000\r")
        session.until("> 每 kWh 固定费率：0")
        session.send(b"v")
        session.until(ZH_ELECTRICITY_END, "每 kWh 固定费率：-0.125 -> 0", "请先填写新的生效版本键")
        session.send(b"\r")
        session.until("> 生效版本键：revision-1", "请填写新的生效版本键。")
        assert preferences.read_bytes() == original
        session.send(b"\rrevision-2\rv")
        session.until(ZH_ELECTRICITY_END, "生效版本键：revision-1 -> revision-2", "每 kWh 固定费率：-0.125 -> 0")
        session.send(b"\r")
        session.until(ZH_ELECTRICITY_SAVED)
        saved_zero = json.loads(preferences.read_bytes())
        assert saved_zero == dict(saved, version="revision-2", rate_per_kwh="0",
                                  confirmed_utc=saved_zero["confirmed_utc"])
        assert saved_zero["confirmed_utc"] >= saved["confirmed_utc"]
        saved_bytes = preferences.read_bytes()

        session.send(UP * 9 + b" " + ESCAPE)
        session.until("未保存的电费设置", "[D] 丢弃")
        session.send(b"d")
        session.until(ZH_SETTINGS, missing=(ZH_ELECTRICITY_REVIEW,))
        assert preferences.read_bytes() == saved_bytes
        session.quit()
    assert_electricity_isolated(preferences, protected)


def exact_plan_fragments(screen):
    return [line[1:line.rfind("|")] for line in screen.splitlines() if re.fullmatch(r"\|.*\| *", line)]


def check_narrow_electricity_plan(cli, driver, root, saved_language):
    now = int(time.time())
    initial = electricity_preferences(
        tariff_enabled=True, exclusions_acknowledged=True, country="fixture-country", region="fixture-region",
        supplier="fixture-supplier", product="fixture-plan", version="flat-v1", currency="USD", rate_per_kwh="0",
        effective_from_utc=now-600, effective_through_utc=now+3600, confirmed_utc=now-60,
    )
    config, preferences, protected = make_electricity_fixture(root / "narrow exact tariff key", saved_language, initial)
    original = preferences.read_bytes()
    pattern = r"""p1!  p2||   p3[]{} p4() p5a\b p6'" p7,; p8:-_   """
    key = (pattern + "".join(f" segment-{i:02x}" for i in range(12)))[:127] + "Z"
    assert len(key) == 128 and "   " in key and r"a\b" in key
    columns, rows = 20, 18
    save = "[Enter] 保存"
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_electricity(session)
        session.send(b"t wrong\r")
        session.until("方案键无效。", join_rows=True)
        session.send(ESCAPE)
        session.until("采集会话板卡能耗", missing=("方案键无效。",), join_rows=True)
        session.send(b"T" + key.encode("ascii") + b"X\r")
        session.until("方案键最多", "个字符。", join_rows=True)
        assert preferences.read_bytes() == original
        session.send(ESCAPE)
        session.until("采集会话板卡能耗", missing=("方案键最多",), join_rows=True)
        session.send(b"T" + key.encode("ascii"))
        fragment_width = columns - 3
        last_fragment = ((len(key) - 1) // fragment_width) * fragment_width
        editor = session.until("|" + key[:fragment_width] + "|", "|" + key[last_fragment:] + "|")
        assert "".join(exact_plan_fragments(editor)) == key, editor
        assert_fits(editor, columns, rows)
        session.send(b"\rv")
        screen = session.until(ZH_ELECTRICITY_WAIT, missing=(save, ZH_ELECTRICITY_END))
        session.send(b"\r" + DOWN)
        advanced = session.until(ZH_ELECTRICITY_WAIT, changed_from=screen, missing=(save, ZH_ELECTRICITY_END))
        assert preferences.read_bytes() == original, "partial Review authorized an unreviewed save"
        fragments = {}
        for _ in range(160):
            assert_fits(screen, columns, rows)
            for fragment in exact_plan_fragments(screen):
                assert fragment in key
                fragments[key.index(fragment)] = fragment
            if ZH_ELECTRICITY_END in screen:
                break
            if advanced is not None:
                screen, advanced = advanced, None
            else:
                session.send(PAGE_DOWN)
                screen = session.until(changed_from=screen)
        else:
            raise AssertionError("electricity Review never showed its final page")
        assert "".join(fragment for _, fragment in sorted(fragments.items())) == key
        assert save in screen and preferences.read_bytes() == original
        session.send(PAGE_UP + b"\r")
        session.until(ZH_ELECTRICITY_WAIT, missing=(save, ZH_ELECTRICITY_END))
        assert preferences.read_bytes() == original, "moving away from final Review failed to disarm Save"
        session.send(PAGE_DOWN)
        session.until(save, ZH_ELECTRICITY_END)
        session.send(b"\r")
        receipt = session.until(ZH_ELECTRICITY_SAVED, "--no-energy", join_rows=True)
        assert_fits(receipt, columns, rows)
        session.quit(chinese_ui=False)
    saved = json.loads(preferences.read_bytes())
    assert saved == dict(initial, rule_model="saved_unit_price_plan", session_tariff_key=key, tariff_enabled=False,
                         confirmed_utc=saved["confirmed_utc"])
    assert saved["confirmed_utc"] > 0

    with Session(cli, driver, config, columns=120, rows=50) as session:
        open_electricity(session)
        session.send(b"t\x7f\rv")
        session.until(ZH_ELECTRICITY_REVIEW, "之前方案键", "草稿方案键", "未选择方案", ZH_ELECTRICITY_END)
        session.send(b"\r")
        session.until(ZH_ELECTRICITY_SAVED)
        session.quit()
    cleared = json.loads(preferences.read_bytes())
    assert cleared == dict(initial, tariff_enabled=False, confirmed_utc=cleared["confirmed_utc"])
    assert cleared["confirmed_utc"] >= saved["confirmed_utc"]
    assert_electricity_isolated(preferences, protected)


def check_narrow_electricity_utc(cli, driver, root, saved_language):
    config, preferences, protected = make_electricity_fixture(root / "compact UTC display", saved_language)
    columns, rows = 20, 12
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_electricity(session)
        session.send(UP * 2)
        session.until("[N]", "生效开始", join_rows=True)
        began = int(time.time())
        session.send(b"N")
        screen = session.until("已设为当前 UTC。", join_rows=True)
        recorded = int(time.time())
        assert_fits(screen, columns, rows)
        exact = "".join(screen.split())
        for value in range(began, recorded + 1):
            iso = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(value))
            if str(value) in exact and iso in exact:
                break
        else:
            raise AssertionError(f"compact N action clipped its Unix seconds or ISO UTC: {screen!r}")
        assert not preferences.exists()
        session.send(ESCAPE)
        session.until("未保存的电费设置", "[D]", join_rows=True)
        session.send(b"d")
        session.until("CanaryMiner /", "设置")
        session.quit(chinese_ui=False)
    assert not preferences.exists()
    assert_electricity_isolated(preferences, protected)


def check_electricity_conflict(cli, driver, root, saved_language):
    config, preferences, protected = make_electricity_fixture(
        root / "private electricity conflict", saved_language, electricity_preferences())
    replacement = (json.dumps(electricity_preferences(supplier="private concurrent fixture")) + "\n").encode("ascii")
    columns, rows = 40, 12
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_electricity(session)
        session.send(b" v")
        screen = session.until(ZH_ELECTRICITY_WAIT, missing=("[Enter] 保存",))
        for _ in range(120):
            assert_fits(screen, columns, rows)
            if ZH_ELECTRICITY_END in screen:
                break
            session.send(PAGE_DOWN)
            screen = session.until(changed_from=screen)
        else:
            raise AssertionError("electricity conflict Review never reached its final page")
        assert "[Enter] 保存" in screen
        preferences.write_bytes(replacement)
        session.send(b"\r")
        hidden = ("private concurrent fixture", "I Inspect", "R Reveal", "schema_version", ZH_ELECTRICITY_SAVED)
        status = ("保存未确认。", "请放大窗口以检查。")
        assert_fits(session.until(*status, missing=hidden), columns, rows)
        session.send(b"r\r")
        assert_fits(session.until(*status, missing=hidden), columns, rows)
        assert preferences.read_bytes() == replacement
        session.send(ESCAPE)
        session.terminal.finish()
    assert preferences.read_bytes() == replacement
    assert_electricity_isolated(preferences, protected)

    marker = "private-concurrent-electricity-fixture"
    config, preferences, protected = make_electricity_fixture(
        root / "explicit electricity baseline adoption", saved_language, electricity_preferences())
    replacement = (json.dumps(electricity_preferences(supplier=marker)) + "\n").encode("ascii")
    with Session(cli, driver, config, columns=120, rows=50) as session:
        open_electricity(session)
        session.send(b" v")
        session.until(ZH_ELECTRICITY_END, "[Enter] 保存")
        preferences.write_bytes(replacement)
        session.send(b"\r")
        hidden = (marker, "schema_version", ZH_ELECTRICITY_SAVED)
        session.until("Preferences UNKNOWN - NOT Saved", "Private documents hidden", missing=hidden)
        session.send(b"i")
        session.until("ORIGINAL REQUEST | inspected", "Private documents hidden", missing=hidden)
        session.send(b" \r")
        session.until("ORIGINAL REQUEST | inspected", "[ ] Space Ack; Enter Use", missing=hidden)
        session.send(b"r")
        session.until("PRIVATE local review", "Bytes 0 /", "schema_version", missing=(marker,))
        session.send(b"\t")
        session.until("CURRENT PARSED VALUES | inspected", "PRIVATE local review", marker, join_rows=True)
        session.send(b" ")
        session.until("[x] Space Ack; Enter Use")
        session.send(b"\r")
        session.until("已采用当前文件。之前的保存结果仍未确认。", missing=(ZH_ELECTRICITY_SAVED,))
        session.send(DOWN * 8)
        session.until(f"> 供应商：{marker}")
        assert preferences.read_bytes() == replacement
        session.quit()
    assert preferences.read_bytes() == replacement
    assert_electricity_isolated(preferences, protected)

    config, preferences, protected = make_electricity_fixture(root / "damaged electricity file", saved_language)
    damaged = b'{"schema_version":1,"supplier":"private malformed fixture"}\n'
    preferences.write_bytes(damaged)
    with Session(cli, driver, config, columns=120, rows=42) as session:
        session.until(ZH_SETTINGS)
        session.send(RIGHT * 2 + b"\t\r")
        session.until(ZH_SETTINGS, "无法读取电费设置。原有文件保留。",
                      missing=(ZH_ELECTRICITY_REVIEW, "private malformed fixture"))
        session.quit()
    assert preferences.read_bytes() == damaged
    assert_electricity_isolated(preferences, protected)


def check_electricity_fallback(cli, driver, root, saved_language):
    config, preferences, protected = make_electricity_fixture(root / "electricity neighbor and ASCII", saved_language)
    with Session(cli, driver, config, ("--ascii-ui",), columns=120, rows=42) as session:
        open_electricity(session, chinese=False)
        session.until("Collect session board energy: off", missing=(ZH_ELECTRICITY,))
        session.quit(ascii_only=True)
    with Session(cli, driver, config, columns=120, rows=42) as session:
        session.until(ZH_SETTINGS)
        session.send(RIGHT * 2 + b"\t" + DOWN + b"\r")
        session.until(ZH_TARIFF_DECLARATION, missing=(ZH_ELECTRICITY_REVIEW,))
        session.quit()
    assert not preferences.exists()
    assert_electricity_isolated(preferences, protected)


def check_dashboard_electricity(cli, driver, supervisor, root, saved_language):
    now = int(time.time())
    initial = electricity_preferences(
        collect_energy=True, tariff_enabled=True, exclusions_acknowledged=True, country="fixture-country",
        region="fixture-region", supplier="fixture-supplier", product="fixture-plan", version="active-v1",
        currency="USD", rate_per_kwh="0.27", effective_from_utc=now-600, effective_through_utc=now+3600,
        confirmed_utc=now-60,
    )
    config, preferences, protected = make_electricity_fixture(root / "frozen running electricity", saved_language, initial)
    options = ("--fixture-electricity",)
    with Session(cli, driver, config, options, columns=120, rows=60, supervisor=supervisor) as session:
        showing = (ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS, ZH_ELECTRICITY_DASHBOARD)
        session.until(*showing, "0.27 USD/kWh", "N/A (no covered power interval)", missing=("1.25 USD/kWh",))
        session.send(b"s")
        open_electricity(session)
        session.until("当前采集：开启", "当前费率：0.27 USD/kWh | active-v1")
        session.send(DOWN * 10 + b"\rnext-v2\r" + DOWN * 2 + b"\r1.25\rv")
        session.until(ZH_ELECTRICITY_END, "每 kWh 固定费率：0.27 -> 1.25", "0.27 USD/kWh | active-v1")
        assert json.loads(preferences.read_bytes()) == initial
        session.send(b"\r")
        session.until(ZH_ELECTRICITY_SAVED, "当前采集：开启", "当前费率：0.27 USD/kWh | active-v1")
        saved = json.loads(preferences.read_bytes())
        assert saved == dict(initial, version="next-v2", rate_per_kwh="1.25", confirmed_utc=saved["confirmed_utc"])
        session.send(ESCAPE)
        session.until(ZH_SETTINGS)
        session.send(ESCAPE)
        session.until(*showing, "0.27 USD/kWh", "N/A (no covered power interval)", missing=("1.25 USD/kWh",))
        session.quit()

    with Session(cli, driver, config, options, columns=120, rows=60, supervisor=supervisor) as session:
        session.until(*showing, "1.25 USD/kWh", missing=("0.27 USD/kWh",))
        session.quit()

    with Session(cli, driver, config, ("--fixture-electricity-no-energy",), columns=120, rows=60,
                 supervisor=supervisor) as session:
        session.until(ZH_DASHBOARD_SETTINGS, missing=(ZH_ELECTRICITY_DASHBOARD, "1.25 USD/kWh"))
        session.send(b"s")
        open_electricity(session)
        session.until("--no-energy", "> 采集会话板卡能耗：开启", missing=("1.25 USD/kWh",))
        session.send(DOWN + b" v")
        session.until(ZH_ELECTRICITY_END, "显示能耗部分：开启 -> 关闭", "--no-energy")
        session.send(b"\r")
        session.until(ZH_ELECTRICITY_SAVED, "--no-energy", missing=("1.25 USD/kWh",))
        suppressed = json.loads(preferences.read_bytes())
        assert suppressed == dict(saved, show_energy=False, confirmed_utc=suppressed["confirmed_utc"])
        session.quit()
    assert_electricity_isolated(preferences, protected)


def electricity_settings(cli, driver=None, supervisor=None):
    saved_language = (json.dumps({
        "schema_version": 1, "language": "zh-Hans", "formatting_locale": "en", "digits": "latin",
        "text_order": "logical", "direction": "auto", "ambiguous_cells": 1, "emoji_cells": 2, "grouping": True,
    }) + "\n").encode("ascii")
    with tempfile.TemporaryDirectory(prefix="canary-electricity-terminal-") as temporary:
        root = Path(temporary)
        check_electricity_fields(cli, driver, root, saved_language)
        check_narrow_electricity_plan(cli, driver, root, saved_language)
        check_narrow_electricity_utc(cli, driver, root, saved_language)
        check_electricity_conflict(cli, driver, root, saved_language)
        check_electricity_fallback(cli, driver, root, saved_language)
        if supervisor:
            check_dashboard_electricity(cli, driver, supervisor, root, saved_language)
    terminal = "Windows ConPTY" if driver else "Linux PTY"
    running = " and frozen-session Dashboard" if supervisor else ""
    print(f"{terminal}: localized electricity, exact tariff and UTC, review, receipts, ASCII fallback{running} passed")


def tariff_json(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":"))


def make_tariff_environment(directory, electricity=None):
    language = {
        "schema_version": 1, "language": "zh-Hans", "formatting_locale": "en", "digits": "latin",
        "text_order": "logical", "direction": "auto", "ambiguous_cells": 1, "emoji_cells": 2, "grouping": True,
    }
    config, electricity_file, protected = make_electricity_fixture(
        directory, (json.dumps(language) + "\n").encode("ascii"), electricity,
    )
    if electricity is not None:
        protected[electricity_file] = electricity_file.read_bytes()
    declaration = electricity_file.with_name("tariff-declaration.json")
    return config, declaration, protected


def make_tariff_fixture(directory, example, electricity=None):
    config, declaration, protected = make_tariff_environment(directory, electricity)
    model = json.loads(example.read_text(encoding="utf-8"))
    now = int(time.time())
    # Keep the synthetic publication and cycle boundary earlier than the test's confirmation clock.
    shift = (now // 86400 - 1) * 86400000 + 28800000 - model["opening"]["cycle_begin_utc_ms"]

    def shift_instants(value):
        if isinstance(value, dict):
            for key, item in value.items():
                if key.endswith("_utc_ms"):
                    value[key] = item + shift
                else:
                    shift_instants(item)
        elif isinstance(value, list):
            for item in value:
                shift_instants(item)

    shift_instants(model)
    model["confirmed_utc"] = now - 120
    # A run of literal spaces crosses a review row boundary at the test width.
    model["source_reference"] = 'synthetic-original' + ' ' * 40 + 'record|"quote"\\path'
    model["plan"]["revisions"][0]["calendar"][0]["rate_per_kwh"] = "-0.4"
    # Deliberately use a valid, non-canonical spelling to identify a premature write.
    declaration.write_text(json.dumps(model, indent=2) + "\n", encoding="utf-8")
    return config, declaration, protected, model


def assert_tariff_isolated(declaration, protected):
    for path, contents in protected.items():
        assert path.read_bytes() == contents, f"tariff declaration changed {path.name}"
    for name in ("electricity-preferences.json", "ui-preferences.json", "game-preferences.json",
                 "pool-security-preferences.json", "accepted-history.sqlite3", "energy-persistence.json"):
        path = declaration.with_name(name)
        assert path in protected or not path.exists(), f"tariff declaration created {name}"


def open_tariff_declaration(session, *, chinese=True):
    session.until(ZH_SETTINGS if chinese else EN_SETTINGS)
    session.send(RIGHT * 2 + b"\t" + DOWN + b"\r")
    return session.until(ZH_TARIFF_DECLARATION if chinese else EN_TARIFF_DECLARATION, join_rows=True)


def edit_tariff_string(session, field, value):
    session.until(f"> {field}：", join_rows=True)
    session.send(b"\r")
    session.until(f"编辑 {field}", join_rows=True)
    session.send(value.encode("ascii") + b"\r")
    session.until(f"> {field}：{tariff_json(value)}", join_rows=True)


def edit_tariff_identity(session, suffix):
    source = f'terminal-source-{suffix}|"quote"\\path'
    plan = f"terminal-plan-{suffix}"
    opening = f"terminal-opening-{suffix}"
    session.send(DOWN * 2)
    edit_tariff_string(session, "source_reference", source)
    # A changed declaration must use new plan and opening keys.
    session.send(DOWN * 4 + b"\r")
    session.until("路径：plan", "> key：", join_rows=True)
    edit_tariff_string(session, "key", plan)
    session.send(ESCAPE)
    session.until("> plan：", "路径：声明", join_rows=True)
    session.send(DOWN + b"\r")
    session.until("路径：opening", "> key：", join_rows=True)
    edit_tariff_string(session, "key", opening)
    session.send(ESCAPE)
    session.until("> opening：", "路径：声明", join_rows=True)
    return source, plan, opening


def tariff_review_end(session, screen, columns, rows, *, step=DOWN):
    seen = []
    for _ in range(256):
        assert_fits(screen, columns, rows)
        seen.append(screen)
        if ZH_TARIFF_END in screen:
            assert ZH_TARIFF_SUBMIT in "".join(line.strip() for line in screen.splitlines())
            return screen, seen
        assert ZH_TARIFF_SUBMIT not in "".join(line.strip() for line in screen.splitlines())
        session.send(step)
        screen = session.until(changed_from=screen)
    raise AssertionError("tariff Review never reached the fully delivered end")


def assert_tariff_review_documents(screens, initial, changed):
    # Consecutive frames advance by one physical row. JSON row delimiters separate
    # original spaces from the Windows console's padding.
    document_rows = []
    previous = None
    for screen in screens:
        lines = [line.rstrip(" ") for line in screen.splitlines() if line.strip()]
        footer = next(i for i, line in enumerate(lines) if "滚动 [Esc] 编辑 [Q] 停止" in line)
        body = lines[1:footer]
        if previous is None:
            document_rows.extend(body)
        else:
            assert body[:-1] == previous[1:], "Review skipped rows or repeated a stale frame"
            document_rows.append(body[-1])
        previous = body
    before = document_rows.index("当前编辑基线 JSON（原始值）")
    after = document_rows.index("本次申报 JSON（草稿）")
    end = next(i for i, line in enumerate(document_rows) if line.startswith("保存仅标记本地确认时间"))
    draft = dict(initial, source_reference=changed[0], plan=dict(initial["plan"], key=changed[1]),
                 opening=dict(initial["opening"], key=changed[2]))

    def payload(rows):
        assert rows and all(len(row) >= 2 and row.startswith("|") and row.endswith("|") for row in rows)
        return "".join(row[1:-1] for row in rows)

    original_rows = document_rows[before + 1:after]
    assert any(row.endswith(" |") for row in original_rows), "fixture missed the literal row-ending space"
    assert payload(original_rows) == tariff_json(initial)
    assert payload(document_rows[after + 1:end]) == tariff_json(draft)
    changes = "\n".join(document_rows[:before])
    assert all(field in changes for field in ("source_reference", "plan.key", "opening.key"))


def hold_tariff_bytes(session, declaration, expected):
    deadline = time.monotonic() + 0.60
    while time.monotonic() < deadline:
        session.terminal.screen()
        assert declaration.read_bytes() == expected, "buffered input wrote the tariff declaration"
        time.sleep(0.02)


def tariff_bytes_after_save(declaration, initial, changed, started):
    contents = declaration.read_bytes()
    saved = json.loads(contents)
    stamp = saved["confirmed_utc"]
    assert started <= stamp <= int(time.time())
    assert saved == dict(initial, source_reference=changed[0], plan=dict(initial["plan"], key=changed[1]),
                         opening=dict(initial["opening"], key=changed[2]), confirmed_utc=stamp)
    assert contents == (tariff_json(saved) + "\n").encode("utf-8")
    return contents


def check_tariff_nested_draft(session, declaration, untouched, columns, rows):
    session.send(DOWN * 6 + b"\r")
    session.until("路径：plan", join_rows=True)
    session.send(DOWN * 11 + b"\r")
    session.until("路径：plan.revisions", "> 行 0：", join_rows=True)
    session.send(b"\r")
    session.until("路径：plan.revisions[0]", join_rows=True)
    session.send(DOWN * 7 + b"\r")
    session.until("路径：plan.revisions[0].calendar", "> 行 0：", join_rows=True)
    session.send(b"a")
    session.until("已添加空白行", "> 行 1：", join_rows=True)
    session.send(b"x")
    session.until("移除草稿行 1", "[Esc] 取消", join_rows=True)
    session.send(ESCAPE)
    session.until("> 行 1：", missing=("移除草稿行 1",), join_rows=True)
    session.send(b"x")
    session.until("移除草稿行 1", join_rows=True)
    session.send(b"\r")
    session.until("仅从草稿移除", "> 行 0：", missing=("> 行 1：",), join_rows=True)
    session.send(b"\r")
    session.until("路径：plan.revisions[0].calendar[0]", join_rows=True)
    session.send(DOWN * 5 + b"\r")
    session.until("编辑 priority", join_rows=True)
    session.send(b"bad\r")
    session.until("仅整数", "> bad_", join_rows=True)
    assert declaration.read_bytes() == untouched
    session.send(ESCAPE)
    session.until("> priority：1", missing=("仅整数",), join_rows=True)
    session.send(b"\r-1\r")
    session.until("> priority：-1", join_rows=True)
    session.send(b"v")
    first = session.until(ZH_TARIFF_REVIEW, join_rows=True)
    tariff_review_end(session, first, columns, rows)
    hold_tariff_bytes(session, declaration, untouched)
    session.send(b"\r")
    problem = session.until("plan.revisions[0].calendar[0].priority", "需要指定单位内的有界非负整数",
                            "> priority：-1", missing=(ZH_TARIFF_SAVED,), join_rows=True)
    # The typed error returns to the offending array row without altering the persisted declaration.
    hold_tariff_bytes(session, declaration, untouched)
    session.send(b"\r1\r")
    screen = session.until("> priority：1", changed_from=problem, join_rows=True)
    for destination in ("plan.revisions[0].calendar", "plan.revisions[0]", "plan.revisions", "plan", "声明"):
        session.send(ESCAPE)
        screen = session.until("路径：" + destination, changed_from=screen, join_rows=True)
    assert declaration.read_bytes() == untouched


def check_tariff_save(cli, driver, root, example):
    config, declaration, protected, initial = make_tariff_fixture(root / "local tariff review", example)
    untouched = declaration.read_bytes()
    columns, rows = 119, 22
    started = int(time.time())
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_tariff_declaration(session)
        check_tariff_nested_draft(session, declaration, untouched, columns, rows)
        # Navigate back to top selection without closing the declaration.
        session.send(UP * 6)
        session.until("> schema_version：1", join_rows=True)
        changed = edit_tariff_identity(session, "idle-v2")
        session.send(b"v")
        first = session.until(ZH_TARIFF_REVIEW, missing=(ZH_TARIFF_SUBMIT,), join_rows=True)
        session.send(F2 + b"\r")
        hold_tariff_bytes(session, declaration, untouched)
        ready, seen = tariff_review_end(session, first, columns, rows)
        assert_tariff_review_documents(seen, initial, changed)
        hold_tariff_bytes(session, declaration, untouched)
        session.send(UP)
        back = session.until(changed_from=ready, missing=(ZH_TARIFF_END, ZH_TARIFF_SUBMIT), join_rows=True)
        # One native write reaches the end and queues stale F2/Enter on that transition.
        session.send(DOWN + F2 + b"\r" * (32 if driver else 320))
        ready = session.until(ZH_TARIFF_END, ZH_TARIFF_SUBMIT, changed_from=back, join_rows=True)
        hold_tariff_bytes(session, declaration, untouched)
        if isinstance(session.terminal, LinuxPty):
            session.terminal.resize(columns, 10)
            session.send(F2 + b"\r")
            short = session.until("请调整至至少 12 行。", missing=(ZH_TARIFF_SUBMIT,), join_rows=True)
            assert_fits(short, columns, 10)
            hold_tariff_bytes(session, declaration, untouched)
            session.terminal.resize(columns, rows)
            screen = session.until(changed_from=short)
            tariff_review_end(session, screen, columns, rows, step=PAGE_DOWN)
            hold_tariff_bytes(session, declaration, untouched)
        session.send(DOWN + PAGE_DOWN)
        session.until(ZH_TARIFF_END, ZH_TARIFF_SUBMIT, join_rows=True)
        hold_tariff_bytes(session, declaration, untouched)
        session.send(F2)
        session.until(ZH_TARIFF_SAVED, missing=(ZH_TARIFF_SUBMIT,), join_rows=True)
        saved = tariff_bytes_after_save(declaration, initial, changed, started)
        session.quit()

    with Session(cli, driver, config, columns=119, rows=30) as session:
        open_tariff_declaration(session)
        session.send(DOWN * 2)
        session.until(f"> source_reference：{tariff_json(changed[0])}", join_rows=True)
        session.send(b"p")
        session.until(ZH_TARIFF_COMPARISON, missing=(ZH_TARIFF_DECLARATION, EN_TARIFF_COMPARISON))
        session.send(ESCAPE)
        session.until(ZH_TARIFF_DECLARATION)
        wait_for_terminal_repaint(session)
        session.quit()
    assert declaration.read_bytes() == saved
    assert_tariff_isolated(declaration, protected)


def check_tariff_stop_and_fallback(cli, driver, root, example):
    config, declaration, protected, _ = make_tariff_fixture(root / "tariff stop and fallback", example)
    untouched = declaration.read_bytes()
    non_tty = subprocess.run([cli, "settings", "--config", config, "--no-market", "--no-energy"],
                             stdin=subprocess.DEVNULL, capture_output=True, timeout=TIMEOUT)
    assert non_tty.returncode == 2
    assert declaration.read_bytes() == untouched
    with Session(cli, driver, config, ("--ascii-ui",), columns=120, rows=40) as session:
        open_tariff_declaration(session, chinese=False)
        session.send(b"v")
        session.until("Review tariff-declaration.json ONLY", missing=(ZH_TARIFF_REVIEW, ZH_TARIFF_END))
        session.quit(ascii_only=True)

    columns, rows = 119, 22
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_tariff_declaration(session)
        session.send(b"v")
        first = session.until(ZH_TARIFF_REVIEW, join_rows=True)
        ready, _ = tariff_review_end(session, first, columns, rows, step=PAGE_DOWN)
        hold_tariff_bytes(session, declaration, untouched)
        session.send(UP)
        session.until(changed_from=ready, missing=(ZH_TARIFF_END, ZH_TARIFF_SUBMIT), join_rows=True)
        session.send(DOWN + F2 + b"\r" * (8 if driver else 320) + b"q")
        raw = session.terminal.finish()
        assert b"Settings closed. No mining was started." in raw
    assert declaration.read_bytes() == untouched
    assert_tariff_isolated(declaration, protected)


def check_tariff_missing_template(cli, driver, root):
    config, declaration, protected = make_tariff_environment(root / "missing tariff declaration")
    columns, rows = 120, 42
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_tariff_declaration(session)
        session.until("> schema_version：1", 'country：""', 'source_reference：""', "acknowledged：false",
                      join_rows=True)
        session.send(b"v")
        first = session.until(ZH_TARIFF_REVIEW, join_rows=True)
        _, seen = tariff_review_end(session, first, columns, rows, step=PAGE_DOWN)
        assert any("当前编辑基线 JSON（原始值）" in page for page in seen)
        assert not declaration.exists()
        session.quit()
    assert not declaration.exists()
    assert not declaration.with_name(declaration.name + ".lock").exists()
    assert_tariff_isolated(declaration, protected)


def maximum_legacy_tariff(model):
    # Two consecutive 12-hour revisions with 240 three-minute rates apiece.
    first = model["plan"]["revisions"][0]
    begin = first["begin_utc_ms"]
    published = first["published_utc_ms"]
    interval = 180000
    rows = 240
    revisions = []
    for index in range(2):
        start = begin + index * rows * interval
        rates = [dict(begin_utc_ms=start + position * interval, end_utc_ms=start + (position + 1) * interval,
                      published_utc_ms=published, rate_per_kwh="1") for position in range(rows)]
        revisions.append(dict(first, key=f"legacy-boundary-{index}", begin_utc_ms=start,
                              end_utc_ms=start + rows * interval, time_mode="dynamic", base_rate_per_kwh="0",
                              calendar=[], dynamic=rates))
    model["plan"]["revisions"] = revisions
    limit = 65536
    remaining = limit - len(tariff_json(model).encode("ascii"))
    assert remaining > 0
    for revision in revisions:
        for rate in revision["dynamic"]:
            digits = min(37, remaining)
            rate["rate_per_kwh"] += "1" * digits
            remaining -= digits
    legacy = tariff_json(model).encode("ascii")
    assert remaining == 0 and len(legacy) == limit and legacy.endswith(b"}")
    return legacy


def check_maximum_legacy_tariff(cli, driver, root, example):
    config, declaration, protected, model = make_tariff_fixture(root / "maximum legacy tariff", example)
    original = maximum_legacy_tariff(model)
    declaration.write_bytes(original)
    with Session(cli, driver, config, columns=120, rows=42) as session:
        open_tariff_declaration(session)
        session.send(DOWN * 6 + b"\r")
        session.until("路径：plan", join_rows=True)
        session.send(DOWN * 11 + b"\r")
        session.until("路径：plan.revisions", "> 行 0：", join_rows=True)
        session.send(b"\r")
        session.until("路径：plan.revisions[0]", '> key："legacy-boundary-0"', join_rows=True)
        edit_tariff_string(session, "key", "legacy-boundary-0-longer")
        assert declaration.read_bytes() == original
        session.send(b"v")
        session.until("声明超过 64 KiB。", "> key：", missing=(ZH_TARIFF_REVIEW, ZH_TARIFF_SUBMIT, "请调整"),
                      join_rows=True)
        hold_tariff_bytes(session, declaration, original)
        session.quit()
    assert declaration.read_bytes() == original
    assert not declaration.with_name(declaration.name + ".lock").exists()
    assert_tariff_isolated(declaration, protected)


def check_tariff_conflict_and_corrupt(cli, driver, root, example):
    config, declaration, protected, initial = make_tariff_fixture(root / "tariff conflict", example)
    untouched = declaration.read_bytes()
    marker = "private-tariff-concurrent-source"
    concurrent = dict(initial, source_reference=marker, plan=dict(initial["plan"], key="private-plan-concurrent"),
                      opening=dict(initial["opening"], key="private-opening-concurrent"))
    replacement = (tariff_json(concurrent) + "\n").encode("ascii")
    with Session(cli, driver, config, columns=120, rows=55) as session:
        open_tariff_declaration(session)
        changed = edit_tariff_identity(session, "conflict-v2")
        session.send(b"v")
        tariff_review_end(session, session.until(ZH_TARIFF_REVIEW, join_rows=True), 120, 55)
        hold_tariff_bytes(session, declaration, untouched)
        declaration.write_bytes(replacement)
        session.send(b"\r")
        hidden = (marker, changed[0], "schema_version", ZH_TARIFF_SAVED)
        session.until("Preferences UNKNOWN - NOT Saved", "Private documents hidden", missing=hidden)
        session.send(b"\r")
        session.until("Preferences UNKNOWN - NOT Saved", "Private documents hidden", missing=hidden)
        session.quit()
    assert declaration.read_bytes() == replacement
    assert_tariff_isolated(declaration, protected)

    corrupt = b'{"schema_version":1,"source_reference":"private-damaged-tariff-marker"}\n'
    declaration.write_bytes(corrupt)
    with Session(cli, driver, config, columns=120, rows=42) as session:
        session.until(ZH_SETTINGS)
        session.send(RIGHT * 2 + b"\t" + DOWN + b"\r")
        session.until(ZH_SETTINGS, "无法读取电价申报。原有文件保留。",
                      missing=(ZH_TARIFF_REVIEW, "private-damaged-tariff-marker"))
        session.quit()
        assert b"private-damaged-tariff-marker" not in session.terminal.raw
    assert declaration.read_bytes() == corrupt
    assert_tariff_isolated(declaration, protected)


def check_dashboard_tariff(cli, driver, supervisor, root, example):
    now = int(time.time())
    old_key = "synthetic-running-energy-only"
    electricity = electricity_preferences(
        collect_energy=True, exclusions_acknowledged=True, confirmed_utc=now-60,
        rule_model="saved_unit_price_plan", session_tariff_key=old_key,
    )
    config, declaration, protected, initial = make_tariff_fixture(root / "running tariff", example, electricity)
    begin, end = (now - 3600) * 1000, (now + 3600) * 1000
    plan = initial["plan"]
    plan.update(key=old_key, tiers="none", cycle_charge="0", subtotal_multiplier="1")
    plan["revisions"][0].update(begin_utc_ms=begin, end_utc_ms=end, published_utc_ms=begin, time_mode="constant",
                               base_rate_per_kwh="0.27", charge_per_civil_day="0", calendar=[], dynamic=[], bands=[])
    initial["opening"].update(cycle_begin_utc_ms=begin, cycle_end_utc_ms=end, through_utc_ms=begin)
    declaration.write_bytes((tariff_json(initial) + "\n").encode("ascii"))
    untouched = declaration.read_bytes()
    showing = (ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS, ZH_ELECTRICITY_DASHBOARD, old_key, "0.27 USD/kWh")
    columns, rows = 120, 55
    with Session(cli, driver, config, ("--fixture-electricity",), columns=columns, rows=rows,
                 supervisor=supervisor) as session:
        session.until(*showing)
        session.send(b"s")
        open_tariff_declaration(session)
        changed = edit_tariff_identity(session, "running-v2")
        session.send(b"v")
        tariff_review_end(session, session.until(ZH_TARIFF_REVIEW, join_rows=True), columns, rows)
        hold_tariff_bytes(session, declaration, untouched)
        session.send(b"\r")
        session.until(ZH_TARIFF_SAVED, join_rows=True)
        saved = tariff_bytes_after_save(declaration, initial, changed, now)
        wait_for_terminal_repaint(session)
        session.send(ESCAPE)
        session.until(ZH_SETTINGS, missing=(ZH_TARIFF_DECLARATION,))
        session.send(ESCAPE)
        session.until(*showing, missing=(changed[0], changed[1], changed[2]))
        session.quit()  # The synthetic supervisor also requires exactly one worker launch.
    assert declaration.read_bytes() == saved
    assert_tariff_isolated(declaration, protected)


def tariff_declaration_settings(cli, driver, supervisor, example):
    with tempfile.TemporaryDirectory(prefix="canary-native-tariff-") as temporary:
        root = Path(temporary)
        check_tariff_missing_template(cli, driver, root)
        check_tariff_save(cli, driver, root, example)
        check_maximum_legacy_tariff(cli, driver, root, example)
        check_tariff_stop_and_fallback(cli, driver, root, example)
        check_tariff_conflict_and_corrupt(cli, driver, root, example)
        if supervisor:
            check_dashboard_tariff(cli, driver, supervisor, root, example)
    terminal = "Windows ConPTY" if driver else "Linux PTY"
    running = ", frozen Dashboard" if supervisor else ""
    print(f"{terminal}: localized tariff declaration, exact review, fresh confirmation, receipts, ASCII fallback{running} passed")


COMPARISON_RESULTS = (
    "不挖矿剩余电费：0.270000 USD",
    "挖矿剩余电费：1.080000 USD",
    "差额（挖矿 − 不挖矿）：0.810000 USD",
)
COMPARISON_INVALID_WATTS = "请输入两个非负瓦数。"


def make_comparison_fixture(directory, example, *, scenario="standard", running=False):
    now = int(time.time())
    key = "synthetic-comparison-running"
    electricity = electricity_preferences(
        collect_energy=running, exclusions_acknowledged=running, confirmed_utc=now - 60,
        rule_model="saved_unit_price_plan", session_tariff_key=key,
    ) if running else None
    config, declaration, protected = make_tariff_environment(directory, electricity)
    model = json.loads(example.read_bytes())
    model["confirmed_utc"] = now - 60
    begin, end = (now - 3600) * 1000, (now + 3600) * 1000
    model["plan"].update(key=key, tiers="none", cycle_charge="0", subtotal_multiplier="1")
    revision = model["plan"]["revisions"][0]
    revision.update(begin_utc_ms=begin, end_utc_ms=end, published_utc_ms=begin, time_mode="constant",
                    base_rate_per_kwh="0.27", charge_per_civil_day="0", calendar=[], dynamic=[], bands=[])
    opening = model["opening"]
    opening.update(cycle_begin_utc_ms=begin, cycle_end_utc_ms=end, through_utc_ms=begin)
    if scenario == "signed":
        model["schema_version"] = 12
        opening["cycle_end_utc_ms"] = revision["end_utc_ms"] = begin + 3_600_000
        revision["base_rate_per_kwh"] = "3"
        model["plan"]["export_payment"] = {"rate_per_kwh": "1", "published_utc_ms": begin}
        opening.update(exported_kwh="0", accrued_export_payment="0")
    elif scenario == "apparent":
        model["schema_version"] = 11
        begin -= begin % 900_000
        end = begin + 900_000
        revision.update(begin_utc_ms=begin, end_utc_ms=end, published_utc_ms=begin, base_rate_per_kwh="1")
        model["demand_charge"] = {
            "window_minutes": 15, "offset_minutes": 0, "published_utc_ms": begin,
            "rate_per_kva": "5", "power_factor_va_places": 6,
        }
        opening.update(cycle_begin_utc_ms=begin, cycle_end_utc_ms=end, through_utc_ms=begin, peak_demand_kva="0")
    elif scenario == "monthly":
        model["schema_version"] = 2
        model["reset_policy"] = {"monthly_day": 31, "clock": model["plan"]["clock"]}
        # Leap day to the following month end. The only price covers the remaining day in cycle one.
        begin, through, first_end, last_end = 1709164800000, 1711756800000, 1711843200000, 1714435200000
        revision.update(begin_utc_ms=begin, end_utc_ms=last_end, published_utc_ms=begin, time_mode="dynamic",
                        base_rate_per_kwh="0", dynamic=[{
                            "begin_utc_ms": through, "end_utc_ms": first_end,
                            "published_utc_ms": begin, "rate_per_kwh": "0.2",
                        }])
        opening.update(cycle_begin_utc_ms=begin, cycle_end_utc_ms=first_end, through_utc_ms=through,
                       imported_kwh="21", accrued_subtotal="2")
    declaration.write_bytes((json.dumps(model, indent=2) + "\n").encode("ascii"))
    protected[declaration] = declaration.read_bytes()
    return config, declaration, protected


def open_whole_meter_comparison(session, *, chinese=True):
    open_tariff_declaration(session, chinese=chinese)
    session.send(b"p")
    title = ZH_TARIFF_COMPARISON if chinese else EN_TARIFF_COMPARISON
    absent = EN_TARIFF_COMPARISON if chinese else ZH_TARIFF_COMPARISON
    declaration = ZH_TARIFF_DECLARATION if chinese else EN_TARIFF_DECLARATION
    return session.until(title, missing=(absent, declaration))


def assert_comparison_isolated(declaration, protected, original_files):
    assert_tariff_isolated(declaration, protected)
    assert set(declaration.parent.iterdir()) == original_files, "whole-meter comparison changed state files"


def check_whole_meter_comparison(cli, driver, root, example):
    config, declaration, protected = make_comparison_fixture(root / "whole-meter", example)
    original_files = set(declaration.parent.iterdir())
    columns, rows = 60, 12
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_whole_meter_comparison(session)
        session.send(b"500\t2000\r")
        result = session.until(*COMPARISON_RESULTS, missing=(COMPARISON_INVALID_WATTS,))
        assert_fits(result, columns, rows)
        assert_comparison_isolated(declaration, protected, original_files)
        session.send(b"x\r")
        session.until(COMPARISON_INVALID_WATTS, missing=COMPARISON_RESULTS)
        session.send(ESCAPE)
        session.until(ZH_TARIFF_DECLARATION, missing=(ZH_TARIFF_COMPARISON,))
        wait_for_terminal_repaint(session)
        session.send(b"p")
        session.until(ZH_TARIFF_COMPARISON, missing=(COMPARISON_INVALID_WATTS, *COMPARISON_RESULTS))
        session.send(b"\r")
        session.until(COMPARISON_INVALID_WATTS, missing=COMPARISON_RESULTS)
        session.send(b"500\t2000\r")
        session.until(*COMPARISON_RESULTS)
        # Start another comparison and cancel it before returning to the declaration.
        session.send(b"\r" + ESCAPE)
        replaced = (ZH_TARIFF_COMPARISON, ZH_TARIFF_REVIEW, ZH_TARIFF_SAVED, *COMPARISON_RESULTS)
        session.until(ZH_TARIFF_DECLARATION, missing=replaced)
        wait_for_terminal_repaint(session)
        session.until(ZH_TARIFF_DECLARATION, "> schema_version：1", missing=replaced)
        assert_comparison_isolated(declaration, protected, original_files)
        session.send(b"p")
        session.until(ZH_TARIFF_COMPARISON, missing=COMPARISON_RESULTS)
        session.quit()
    assert_comparison_isolated(declaration, protected, original_files)

    with Session(cli, driver, config, ("--ascii-ui",)) as session:
        open_whole_meter_comparison(session, chinese=False)
        session.send(b"500\t2000\r")
        session.until("0.270000 USD", "1.080000 USD", "Difference (with - without): 0.810000 USD")
        session.quit(ascii_only=True)
    assert_comparison_isolated(declaration, protected, original_files)


def check_signed_whole_meter_comparison(cli, driver, root, example):
    config, declaration, protected = make_comparison_fixture(root / "signed whole-meter", example, scenario="signed")
    original_files = set(declaration.parent.iterdir())
    with Session(cli, driver, config) as session:
        open_whole_meter_comparison(session)
        session.send(b"-1000\t+1000\r")
        session.until("不挖矿净额：-1.000000 USD", "挖矿净额：3.000000 USD",
                      "差额（挖矿 − 不挖矿）：4.000000 USD")
        session.quit()
    assert_comparison_isolated(declaration, protected, original_files)


def check_long_whole_meter_comparison(cli, driver, root, example):
    config, declaration, protected = make_comparison_fixture(root / "long whole-meter", example, scenario="signed")
    model = json.loads(declaration.read_bytes())
    model["plan"]["revisions"][0]["base_rate_per_kwh"] = str(10**37)
    declaration.write_bytes((json.dumps(model, indent=2) + "\n").encode("ascii"))
    protected[declaration] = declaration.read_bytes()
    original_files = set(declaration.parent.iterdir())
    # At 1000 and 2000 kWh, the two exact totals and their difference use all 48 amount characters.
    without_mining = f"{10**40}.000000 USD"
    with_mining = f"{2 * 10**40}.000000 USD"
    difference = "差额（挖矿 − 不挖矿）："
    paging = "[PgUp/PgDn]"
    inputs = ("不挖矿（净 W）：1000000", "> 挖矿（净 W）：2000000")
    columns, rows = 60, 12
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_whole_meter_comparison(session)
        session.send(b"1000000\t2000000\r")
        first = session.until(*inputs, without_mining, paging, "[Esc]", "[Q]", missing=(difference,))
        assert_fits(first, columns, rows)
        session.send(PAGE_DOWN)
        last = session.until(difference, without_mining, with_mining, paging, "[Esc]", "[Q]", changed_from=first)
        assert_fits(last, columns, rows)
        assert last.count(without_mining) == 2, f"baseline and difference must both retain the exact quantity: {last!r}"
        session.send(PAGE_UP)
        assert session.until(*inputs, without_mining, paging, missing=(difference,), changed_from=last) == first
        # The Linux PTY harness can change terminal dimensions after startup.
        if isinstance(session.terminal, LinuxPty):
            session.terminal.resize(columns, rows - 1)
            hidden = (*inputs, without_mining, with_mining, "[Enter] 比较", paging)
            warning = "请调整至至少 60 列和 12 行。"
            assert_fits(session.until(warning, "[Esc]", "[Q]", missing=hidden), columns, rows - 1)
            session.send(b"\t9\r" + PAGE_DOWN)
            wait_for_terminal_repaint(session)
            assert_comparison_isolated(declaration, protected, original_files)
            session.terminal.resize(columns, rows)
            assert session.until(*inputs, without_mining, paging, missing=(warning, difference)) == first
            session.send(PAGE_DOWN)
            assert session.until(difference, without_mining, with_mining, paging) == last

            # A delivered declaration fallback must also accept a fresh Esc at this width.
            session.terminal.resize(19, rows)
            session.until("整表电价比较", "[Esc]", missing=(without_mining, paging))
            session.send(ESCAPE)
            session.until("请将终端宽度", "[Esc]", missing=("整表电价比较",), join_rows=True)
            wait_for_terminal_repaint(session)
            session.send(ESCAPE)
            session.until("CanaryMiner /", "< Electricity >", missing=("请将终端宽度", "整表电价比较"))
            session.terminal.resize(columns, rows)
            session.until(ZH_SETTINGS, missing=(ZH_TARIFF_DECLARATION, ZH_TARIFF_COMPARISON))
            assert_comparison_isolated(declaration, protected, original_files)
        session.quit()
    assert_comparison_isolated(declaration, protected, original_files)


def check_apparent_whole_meter_comparison(cli, driver, root, example):
    config, declaration, protected = make_comparison_fixture(root / "apparent whole-meter", example, scenario="apparent")
    original_files = set(declaration.parent.iterdir())
    guide = "输入整表 W/VA 或 W@功率因数。"
    results = (
        "不挖矿剩余电费：0.000000 USD",
        "挖矿剩余电费：52.000000 USD",
        "差额（挖矿 − 不挖矿）：52.000000 USD",
    )
    with Session(cli, driver, config) as session:
        open_whole_meter_comparison(session)
        session.until(guide)
        session.send(b"0/0\t8000@0.8\r")
        session.until(*results)
        session.send(ESCAPE)
        session.until(ZH_TARIFF_DECLARATION, missing=(ZH_TARIFF_COMPARISON,))
        wait_for_terminal_repaint(session)
        session.send(b"p")
        session.until(ZH_TARIFF_COMPARISON, guide, missing=("0/0", "8000@0.8", *results))
        session.quit()
    assert_comparison_isolated(declaration, protected, original_files)


def check_recurring_whole_meter_comparison(cli, driver, root, example):
    config, declaration, protected = make_comparison_fixture(root / "recurring whole-meter", example, scenario="monthly")
    original_files = set(declaration.parent.iterdir())
    # The saved opening already accounts for the 2 USD accrued before this remaining day.
    first_cycle = (
        "不挖矿剩余电费：0.000000 USD",
        "挖矿剩余电费：4.800000 USD",
        "差额（挖矿 − 不挖矿）：4.800000 USD",
    )
    missing_price = "第 2 个周期无法比较：动态价格缺口；不向后沿用"
    with Session(cli, driver, config) as session:
        open_whole_meter_comparison(session)
        session.until("周期 1/12")
        session.send(b"0\t1000\r")
        session.until(*first_cycle)
        session.send(RIGHT + b"\r")
        session.until("周期 2/12", missing_price, missing=first_cycle)
        session.send(LEFT + b"\r")
        session.until(*first_cycle, missing=(missing_price,))
        session.quit()
    assert_comparison_isolated(declaration, protected, original_files)


def check_dashboard_whole_meter_comparison(cli, driver, supervisor, root, example):
    config, declaration, protected = make_comparison_fixture(root / "Dashboard whole-meter", example, running=True)
    original_files = set(declaration.parent.iterdir())
    frozen = (
        ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS, ZH_ELECTRICITY_DASHBOARD,
        "synthetic-comparison-running", "0.27 USD/kWh",
    )
    with Session(cli, driver, config, ("--fixture-electricity",), columns=120, rows=55,
                 supervisor=supervisor) as session:
        session.until(*frozen)
        session.send(b"s")
        open_whole_meter_comparison(session)
        session.send(b"500\t2000\r")
        session.until(*COMPARISON_RESULTS)
        session.send(b"\r" + ESCAPE)
        session.until(ZH_TARIFF_DECLARATION, missing=(ZH_TARIFF_COMPARISON,))
        wait_for_terminal_repaint(session)
        session.send(ESCAPE)
        session.until(ZH_SETTINGS, missing=(ZH_TARIFF_DECLARATION,))
        session.send(ESCAPE)
        session.until(*frozen, missing=COMPARISON_RESULTS)
        session.quit()  # The fixture verifies a single synthetic worker start on exit.
    assert_comparison_isolated(declaration, protected, original_files)


def whole_meter_comparison(cli, driver, supervisor, example):
    with tempfile.TemporaryDirectory(prefix="canary-native-comparison-") as temporary:
        root = Path(temporary)
        check_whole_meter_comparison(cli, driver, root, example)
        check_signed_whole_meter_comparison(cli, driver, root, example)
        check_long_whole_meter_comparison(cli, driver, root, example)
        check_apparent_whole_meter_comparison(cli, driver, root, example)
        check_recurring_whole_meter_comparison(cli, driver, root, example)
        if supervisor:
            check_dashboard_whole_meter_comparison(cli, driver, supervisor, root, example)
    terminal = "Windows ConPTY" if driver else "Linux PTY"
    running = ", frozen Dashboard" if supervisor else ""
    print(f"{terminal}: localized whole-meter scenarios, exact arithmetic, cancellation, ASCII fallback{running} passed")


def energy_authorization_config(directory):
    config, language = make_config(directory)
    document = json.loads(config.read_bytes())
    document["devices"] = [AUTHORIZATION_UUID]
    config.write_text(json.dumps(document), encoding="utf-8")
    language.write_text(json.dumps({
        "schema_version": 1, "language": "zh-Hans", "formatting_locale": "en", "digits": "latin",
        "text_order": "logical", "direction": "auto", "ambiguous_cells": 1, "emoji_cells": 2, "grouping": True,
    }) + "\n", encoding="ascii")
    return config, language


def open_energy_authorization(session, *, privacy=False, chinese=True):
    session.until("CanaryMiner /", "设置" if chinese else "Settings")
    if privacy:
        session.send(LEFT * 3 + b"\t" + DOWN * 4)
    else:
        session.send(RIGHT * 2 + b"\t" + DOWN * 3)
    if chinese:
        session.until("能耗持久化", "授权", "[Enter]", join_rows=True)
    else:
        session.until("Energy persistence / authorization [Enter]", join_rows=True)
    session.send(b"\r")
    session.until(ZH_AUTHORIZATION if chinese else EN_AUTHORIZATION, join_rows=True)


def authorization_document(path, *, enrolled, enabled):
    raw = path.read_bytes()
    record = json.loads(raw)
    assert record[0] == "CMEP1" and record[5] == enrolled and record[3][0] is enabled
    assert b"GPU-" not in raw
    return record


def authorization_screen_text(screen):
    return "".join(line.strip() for line in screen.splitlines())


def authorization_review_end(session, screen, *, columns=None, rows=None):
    seen = []
    for _ in range(256):
        if columns is not None:
            assert_fits(screen, columns, rows)
        seen.append(screen)
        if ZH_AUTHORIZATION_END in authorization_screen_text(screen):
            return screen, seen
        session.send(DOWN)
        screen = session.until(changed_from=screen)
    raise AssertionError("Energy authorization Review never reached its delivered final screen")


def settled_authorization_confirmation(session, previous, file=None, original=None, *, wait_seconds=0.20):
    confirmed = session.until(ZH_AUTHORIZATION_END, ZH_AUTHORIZATION_SUBMIT, changed_from=previous, join_rows=True)
    # Let the terminal owner complete its acknowledgement and drain before sending a fresh key.
    deadline = time.monotonic() + wait_seconds
    while time.monotonic() < deadline:
        session.terminal.screen()
        if file is not None:
            actual = file.read_bytes() if file.exists() else None
            assert actual == original, "buffered Enter submitted the authorization"
        time.sleep(0.02)
    return confirmed


def wait_for_terminal_repaint(session):
    # ConPTY's helper drains before acknowledging. The PTY parent drains on a later repaint cycle.
    if not isinstance(session.terminal, LinuxPty):
        return
    goal = session.terminal.raw.count(FRAME_END) + 3
    deadline = time.monotonic() + TIMEOUT
    while time.monotonic() < deadline:
        session.terminal.screen()
        if session.terminal.raw.count(FRAME_END) >= goal:
            return
        time.sleep(0.02)
    raise AssertionError("replacement screen stopped repainting")


def private_authorization_end(session, action, title):
    session.send(action)
    hidden = session.until(title, join_rows=True)
    assert AUTHORIZATION_UUID not in hidden and AUTHORIZATION_OTHER_UUID not in hidden
    session.send(b"i")
    first = session.until(changed_from=hidden, missing=("[I] 显示私密",), join_rows=True)
    final, _ = authorization_review_end(session, first)
    assert ZH_AUTHORIZATION_ACKNOWLEDGE in authorization_screen_text(final), final
    assert ZH_AUTHORIZATION_SUBMIT not in authorization_screen_text(final), final
    return final


def private_authorization_review(session, action, title, *, expected_absent=None):
    final = private_authorization_end(session, action, title)
    if expected_absent is not None:
        assert not expected_absent.exists()
    session.send(b" ")
    settled_authorization_confirmation(session, final, expected_absent)
    session.send(b"\r")


def check_energy_authorization_default_off(cli, driver, root):
    config, language = energy_authorization_config(root / "default-off")
    for privacy in (False, True):
        with Session(cli, driver, config, columns=116, rows=50) as session:
            open_energy_authorization(session, privacy=privacy)
            session.until("未提供授权辅助进程所有者", missing=(AUTHORIZATION_UUID, ZH_AUTHORIZATION_SUBMIT))
            session.quit()
    with Session(cli, driver, config, ("--ascii-ui",), columns=116, rows=50) as session:
        open_energy_authorization(session, privacy=True, chinese=False)
        session.until("no authorization helper owner supplied", missing=(AUTHORIZATION_UUID,))
        session.quit(ascii_only=True)
    assert {item.name for item in language.parent.iterdir()} == {language.name}


def check_energy_authorization_enabled(cli, driver, root, *, supervisor=None):
    config, language = energy_authorization_config(root / "native authorization")
    state = language.parent
    file = state / "energy-persistence.json"
    original_config, original_language = config.read_bytes(), language.read_bytes()
    command = [cli, "settings", "--config", config, "--no-market"]

    with Session(cli, driver, config, columns=116, rows=52, command=command) as session:
        open_energy_authorization(session, privacy=True)
        session.until(ZH_AUTHORIZATION_OFF, ZH_AUTHORIZATION_INACTIVE, "缺失／禁用默认值", missing=(AUTHORIZATION_UUID,))
        session.send(DOWN + b"\r")
        session.until("选取间隔", "1000_")
        bad_inputs = [b"x2000", b"6000000000"]
        if driver is None:
            bad_inputs.append(b"20\x00" + b"00")
        for rejected in bad_inputs:
            session.send(rejected + b"\r")
            session.until("输入有界整数", "选取间隔", join_rows=True)
            assert not file.exists()
            session.send(ESCAPE)
            session.until("选取间隔 ms [500..60000]：1000", join_rows=True)
            session.send(b"\r")
            session.until("1000_")
        session.send(b"2000\r")
        session.until("选取间隔 ms [500..60000]：2000", join_rows=True)
        session.send(b"v")
        frame = session.until("REVIEW SAVE", join_rows=True)
        final, _ = authorization_review_end(session, frame)
        assert ZH_AUTHORIZATION_SUBMIT in authorization_screen_text(final)
        settled_authorization_confirmation(session, None, file)
        session.send(ESCAPE)
        session.until("审阅已取消", join_rows=True)
        assert not file.exists()
        session.quit()

    columns, rows = 20, 18
    with Session(cli, driver, config, columns=columns, rows=rows, command=command) as session:
        open_energy_authorization(session)
        session.until(ZH_AUTHORIZATION_OFF, join_rows=True)
        session.send(b"e")
        hidden = session.until("REVIEW ENROLLMENT", join_rows=True)
        assert AUTHORIZATION_UUID[:12] not in hidden
        session.send(b" \r")
        hidden = session.until("REVIEW ENROLLMENT", "[I] 显示私密", missing=(ZH_AUTHORIZATION_SUBMIT,),
                               join_rows=True)
        assert not file.exists()
        session.send(b"i")
        first = session.until(changed_from=hidden, missing=("[I] 显示私密", ZH_AUTHORIZATION_SUBMIT), join_rows=True)
        session.send(b" \r")
        assert ZH_AUTHORIZATION_END not in authorization_screen_text(first)
        final, screens = authorization_review_end(session, first, columns=columns, rows=rows)
        fragments = {}
        for frame in screens:
            for fragment in exact_plan_fragments(frame):
                if fragment and fragment in AUTHORIZATION_UUID:
                    fragments[AUTHORIZATION_UUID.index(fragment)] = fragment
        assert "".join(part for _, part in sorted(fragments.items())) == AUTHORIZATION_UUID
        assert ZH_AUTHORIZATION_SUBMIT not in authorization_screen_text(final) and not file.exists()
        session.send(b"\r")
        session.until(ZH_AUTHORIZATION_END, ZH_AUTHORIZATION_ACKNOWLEDGE, missing=(ZH_AUTHORIZATION_SUBMIT,),
                      join_rows=True)
        assert not file.exists()
        # One write exceeds the POSIX decoder's batch size or the Windows helper's
        # single-key poll. None of these Enter keys were sent after confirmation.
        session.send(b" " + b"\r" * (32 if driver else 320))
        confirmed = settled_authorization_confirmation(session, final, file)
        session.send(UP)
        back = session.until("已确认。滚至末尾。", changed_from=confirmed, missing=(ZH_AUTHORIZATION_END,), join_rows=True)
        assert not file.exists()
        session.send(DOWN)
        settled_authorization_confirmation(session, back, file)
        if driver is None:
            session.terminal.resize(columns, 10)
            short = session.until("12", missing=(ZH_AUTHORIZATION_SUBMIT,), join_rows=True)
            session.send(b"\r")
            assert not file.exists()
            session.terminal.resize(columns, rows)
            end = session.until(ZH_AUTHORIZATION_END, ZH_AUTHORIZATION_ACKNOWLEDGE, changed_from=short,
                                missing=(ZH_AUTHORIZATION_SUBMIT,), join_rows=True)
            assert_fits(end, columns, rows)
            session.send(b"\r")
            assert not file.exists()
            session.send(b" ")
            settled_authorization_confirmation(session, end, file)
        session.send(b"\r")
        session.until(ZH_AUTHORIZATION_SAVED, join_rows=True)
        registered = authorization_document(file, enrolled=2, enabled=False)
        assert registered[8] == ""
        assert (state / ("energy-history." + registered[6] + ".db")).is_file()
        assert not (state / "energy-persistence.json.collector.lock").exists()
        session.quit(chinese_ui=False)

    with Session(cli, driver, config, columns=116, rows=52, command=command) as session:
        open_energy_authorization(session, privacy=True)
        session.until(ZH_AUTHORIZATION_OFF, ZH_AUTHORIZATION_INACTIVE,
                      missing=(AUTHORIZATION_UUID, registered[6], registered[7][3]))
        enrolled = file.read_bytes()
        session.send(b" ")
        session.until(ZH_AUTHORIZATION_ON)
        session.send(b"v" + b"\r" * (32 if driver else 320))
        final, _ = authorization_review_end(session, session.until("REVIEW SAVE"))
        assert ZH_AUTHORIZATION_SUBMIT in authorization_screen_text(final)
        settled_authorization_confirmation(session, None, file, enrolled, wait_seconds=0.65)
        session.send(b"\r")
        session.until(ZH_AUTHORIZATION_SAVED, ZH_AUTHORIZATION_INACTIVE)
        saved = authorization_document(file, enrolled=2, enabled=True)
        assert saved[6:8] == registered[6:8] and saved[8] == ""
        session.quit()

    saved_bytes = file.read_bytes()
    with Session(cli, driver, config, columns=116, rows=52, command=[*command, "--ascii-ui", "--no-energy"]) as session:
        open_energy_authorization(session, chinese=False)
        session.until("Persist board-energy history: ON", "--no-energy overrides provisioning")
        session.quit(ascii_only=True)
    with Session(cli, driver, config, columns=116, rows=52, command=[*command, "--no-energy"]) as session:
        open_energy_authorization(session)
        session.until("--no-energy", ZH_AUTHORIZATION_ON, ZH_AUTHORIZATION_INACTIVE,
                      missing=(AUTHORIZATION_UUID, registered[6]))
        session.quit()
    assert file.read_bytes() == saved_bytes
    assert original_config == config.read_bytes() and original_language == language.read_bytes()
    assert not (state / "ui-preferences.json").exists()
    if supervisor is not None:
        check_energy_authorization_running(cli, driver, supervisor, config, file)

    corrupt_config, corrupt_language = energy_authorization_config(root / "corrupt")
    corrupt = corrupt_language.parent / "energy-persistence.json"
    invalid_bytes = b'["CMEP1","synthetic broken state"]'
    corrupt.write_bytes(invalid_bytes)
    with Session(cli, driver, corrupt_config, columns=116, rows=52,
                 command=[cli, "settings", "--config", corrupt_config, "--no-market"]) as session:
        open_energy_authorization(session)
        session.until("最后结果：存储不可用", missing=("synthetic broken state", AUTHORIZATION_UUID))
        session.send(b"e")
        session.until("已保存基线不可用或已变化", missing=(ZH_AUTHORIZATION_SUBMIT,), join_rows=True)
        session.quit()
    assert corrupt.read_bytes() == invalid_bytes
    assert not list(corrupt.parent.glob("energy-history.*.db"))

    stop_config, stop_language = energy_authorization_config(root / "buffered stop")
    with Session(cli, driver, stop_config, columns=116, rows=52,
                 command=[cli, "settings", "--config", stop_config, "--no-market"]) as session:
        open_energy_authorization(session)
        session.until(ZH_AUTHORIZATION_OFF, "IDLE")
        private_authorization_end(session, b"e", "REVIEW ENROLLMENT")
        session.send(b" " + b"\r" * (32 if driver else 320) + b"q")
        raw = session.terminal.finish()
        assert b"Settings closed. No mining was started." in raw
        assert not (stop_language.parent / "energy-persistence.json").exists()


def check_energy_authorization_running(cli, driver, supervisor, config, file):
    start_path = file.parent / "fixture-worker-starts.txt"
    command = [supervisor, "--energy-runtime-session-test", file.parent]
    session_ids = []
    for active, requested in ((True, False), (False, True), (True, True)):
        started_before = start_path.read_bytes() if start_path.exists() else b""
        capture = ZH_AUTHORIZATION_FROZEN if active else ZH_AUTHORIZATION_INACTIVE
        initial = ZH_AUTHORIZATION_ON if active else ZH_AUTHORIZATION_OFF
        with Session(cli, driver, config, columns=116, rows=52, supervisor=supervisor, command=command) as session:
            session.until(ZH_DASHBOARD_SETTINGS)
            session.send(b"s")
            open_energy_authorization(session, privacy=True)
            frame = session.until(capture, initial, "IDLE")
            document = authorization_document(file, enrolled=2, enabled=active)
            starts = start_path.read_bytes()
            assert len(starts.splitlines()) == len(started_before.splitlines()) + 1
            session_id = document[8]
            assert session_id and session_id not in frame and document[6] not in frame
            if requested != active:
                session.send(b" ")
                session.until(ZH_AUTHORIZATION_ON if requested else ZH_AUTHORIZATION_OFF, capture)
                session.send(b"v")
                final, _ = authorization_review_end(session, session.until("REVIEW SAVE"))
                assert ZH_AUTHORIZATION_SUBMIT in authorization_screen_text(final)
                settled_authorization_confirmation(session, None, file, file.read_bytes())
                session.send(b"\r")
                session.until(ZH_AUTHORIZATION_SAVED, capture)
                saved = authorization_document(file, enrolled=2, enabled=requested)
                assert saved[8] == session_id and saved[6:8] == document[6:8]
            assert start_path.read_bytes() == starts
            session.quit()
        session_ids.append(session_id)
    assert session_ids[0] == session_ids[1] != session_ids[2]


def check_energy_authorization_uncertain(cli, driver, fixture, worker, root):
    config, language = energy_authorization_config(root / "unknown enrollment")
    state = language.parent
    file = state / "fixture-exit-created.json"
    command = [fixture, worker, state, "--unknown-enroll"]
    with Session(cli, driver, config, columns=116, rows=56, command=command) as session:
        open_energy_authorization(session)
        session.until(ZH_AUTHORIZATION_OFF, "缺失／禁用默认值")
        wait_for_terminal_repaint(session)
        private_authorization_review(session, b"e", "REVIEW ENROLLMENT", expected_absent=file)
        session.until("结果 UNKNOWN", missing=(ZH_AUTHORIZATION_SAVED, AUTHORIZATION_UUID, AUTHORIZATION_OTHER_UUID))
        stored_bytes = file.read_bytes()
        pending = authorization_document(file, enrolled=1, enabled=False)
        assert (state / ("energy-history." + pending[6] + ".db")).is_file()
        wait_for_terminal_repaint(session)
        session.send(b"a")
        session.until("没有已检查的未知请求可确认", missing=("REVIEW INSPECTION",))
        session.send(b"f")
        session.until("检查已 QUEUED", "登记：PENDING", "IDLE", missing=(pending[6], pending[7][3]))
        wait_for_terminal_repaint(session)
        private_authorization_review(session, b"a", "REVIEW INSPECTION")
        session.until("已确认检查", missing=(ZH_AUTHORIZATION_SAVED, AUTHORIZATION_UUID))
        assert file.read_bytes() == stored_bytes
        wait_for_terminal_repaint(session)
        session.send(b"c")
        session.until("确认前必须用 F 检查", missing=("REVIEW CONFIRM",))
        session.send(b"f")
        session.until("检查已 QUEUED", "IDLE", "最后结果：正常", missing=(pending[6], AUTHORIZATION_UUID))
        wait_for_terminal_repaint(session)
        private_authorization_review(session, b"c", "REVIEW CONFIRM")
        session.until(ZH_AUTHORIZATION_SAVED, ZH_AUTHORIZATION_OFF)
        confirmed = authorization_document(file, enrolled=2, enabled=False)
        assert confirmed[6:8] == pending[6:8] and confirmed[8] == ""
        session.quit()


def energy_authorization_settings(cli, driver=None, *, runtime=None, runtime_supervisor=None, fixture=None,
                                  worker=None, installed_runtime=False):
    with tempfile.TemporaryDirectory(prefix="canary-energy-authorization-") as temporary:
        root = Path(temporary)
        if not installed_runtime:
            check_energy_authorization_default_off(cli, driver, root)
        if runtime or installed_runtime:
            check_energy_authorization_enabled(runtime or cli, driver, root, supervisor=runtime_supervisor)
        if fixture and worker:
            check_energy_authorization_uncertain(cli, driver, fixture, worker, root)
    terminal = "Windows ConPTY" if driver else "Linux PTY"
    if runtime or installed_runtime:
        print(f"{terminal}: localized energy authorization, private review, helper receipts, ASCII fallback passed")
    else:
        print(f"{terminal}: localized energy authorization default-off and ASCII fallback passed")


def pool_rule(mode="unchanged", tls="", tcp="", consent=False):
    return {"mode": mode, "tls_url": tls, "plaintext_url": tcp, "plaintext_consent": consent}


def make_pool_fixture(directory, saved_language, saved_game, *, configured_pool=None, donation=False):
    config, language = make_config(directory)
    if configured_pool:
        config_data = dict(json.loads(config.read_bytes()), pools=[configured_pool], donation=donation)
        config.write_text(json.dumps(config_data) + "\n", encoding="utf-8")
    state = language.parent
    game = state / "game-preferences.json"
    runtime = state / "runtime-preferences.json"
    runtime_bytes = b'{"schema_version":1,"work_wait_ms":125,"history_enabled":false}\n'
    language.write_bytes(saved_language)
    game.write_bytes(saved_game)
    runtime.write_bytes(runtime_bytes)
    return config, state / "pool-security-preferences.json", {
        config: config.read_bytes(), language: saved_language, game: saved_game, runtime: runtime_bytes,
    }


def pool_fixture_declarations():
    return {
        "schema_version": 1,
        "user_pools": [pool_rule(), pool_rule("strict_tls", "stratum+ssl://second-fixture.test:8548")],
        "donation": pool_rule(tls="stratum+ssl://donation-fixture.test:9548"),
    }


def assert_pool_isolated(preferences, preserved):
    for path, original in preserved.items():
        assert path.read_bytes() == original, f"Pool Settings changed {path.name}"
    for name in ("ui-preferences.json", "accepted-history.sqlite3"):
        assert not (preferences.parent / name).exists(), f"Pool Settings created {name}"


def open_pool(session, *, chinese=True):
    if chinese:
        session.until("CanaryMiner /", "设置")
    else:
        session.until(EN_SETTINGS)
    session.send(RIGHT * 6 + b"\t\r")
    session.until(ZH_POOL if chinese else EN_POOL)


def check_pool_declarations(cli, driver, root, saved_language, saved_game):
    tls = "stratum+ssl://qdls-fixture.test:8048"
    tcp = "stratum+tcp://qdls-fixture.test:7048"
    changed_tcp = "stratum+tcp://qdls-fixture.test:7049"
    config, preferences, preserved = make_pool_fixture(
        root / "pool declarations", saved_language, saved_game, configured_pool=tcp, donation=True,
    )
    original = pool_fixture_declarations()
    original["donation"]["mode"] = "strict_tls"
    original_bytes = (json.dumps(original, indent=2) + "\n").encode("ascii")
    preferences.write_bytes(original_bytes)

    with Session(cli, driver, config, columns=120, rows=42) as session:
        open_pool(session)
        session.until("> 范围：用户矿池 1", "模式：unchanged", "首个用户矿池传输: 未知", missing=(EN_POOL,))
        session.send(DOWN + b" v")
        session.until("模式：strict_tls", "> TLS URL：未设置", missing=(ZH_POOL_REVIEW,))
        session.send(b"\rstratum+tcp://qdls-fixture.test:8048\r")
        session.until("正确的 stratum", "[Ctrl+C]", missing=("[Q] 停止",))
        session.send(ESCAPE)
        session.until("> TLS URL：未设置", missing=("[Ctrl+C]",))

        # Removing a pasted Tab would silently turn the malformed URL into a valid endpoint.
        session.send(b"\rstratum+ssl://qdls-\tfixture.test:8048\r")
        session.until(ZH_POOL_PRINTABLE_ASCII, "[Ctrl+C]", missing=("[Q] 停止",))
        assert preferences.read_bytes() == original_bytes
        session.send(ESCAPE)
        session.until("> TLS URL：未设置", missing=("[Ctrl+C]",))

        # Q/D/L/S keep their literal meaning within editable ASCII endpoints.
        session.send(b"\rstratum+ssl://QDLS-FIXTURE.test:8048")
        session.until("> stratum+ssl://QDLS-FIXTURE.test:8048_", "[Ctrl+C]", missing=("[Q] 停止",))
        session.send(b"\r" + DOWN + b"\r" + tcp.encode("ascii") + b"\r")
        session.until(f"TLS URL：{tls}", f"> TCP URL：{tcp}")
        session.send(DOWN + b"\rALLOW PLAINTEXT\r")
        session.until("仅在配置优先 TLS", "> ALLOW PLAINTEXT_", missing=(ZH_POOL_REVIEW,))
        session.send(ESCAPE)
        session.until(ZH_POOL_CONSENT_OFF)
        session.send(UP * 3 + b" " + DOWN * 3 + b"\rallow plaintext\r")
        session.until("仅在配置优先 TLS", "> allow plaintext_", missing=(ZH_POOL_REVIEW,))
        session.send(ESCAPE)
        session.until(ZH_POOL_CONSENT_OFF)
        session.send(b"\rALLOW PLAINTEXT \r")
        session.until("仅在配置优先 TLS", "> ALLOW PLAINTEXT _", missing=(ZH_POOL_REVIEW,))
        session.send(ESCAPE)
        session.until(ZH_POOL_CONSENT_OFF)
        for invalid_phrase in ("ALLOW PLAINTEXT！".encode("utf-8"), b"ALLOW PLAIN\tTEXT"):
            session.send(b"\r" + invalid_phrase + b"\r")
            session.until(ZH_POOL_PRINTABLE_ASCII, "[Ctrl+C]", missing=(ZH_POOL_CONSENT_ON, ZH_POOL_REVIEW))
            assert preferences.read_bytes() == original_bytes
            session.send(ESCAPE)
            session.until(ZH_POOL_CONSENT_OFF, missing=("[Ctrl+C]",))
        session.send(b"\rALLOW PLAINTEXT\rv")
        session.until(ZH_POOL_REVIEW, "之前：unchanged", "之后：prefer_tls", tls, tcp, "明文许可：YES",
                      "捐赠 — 独立范围", "没有活动会话", "首个用户矿池的 DNS 主机",
                      "其余用户矿池的 TLS 声明会导致启动被拒绝", "当前构建没有合格的捐赠 TLS 端点",
                      "并清除捐赠 TLS 声明",
                      missing=("Review pool-security-preferences.json only",),
                      join_rows=True)
        assert preferences.read_bytes() == original_bytes
        assert_pool_isolated(preferences, preserved)
        session.send(b"\r")
        session.until(ZH_POOL, ZH_POOL_SAVED, ZH_POOL_CONSENT_ON)
        saved = preferences.read_bytes()
        expected = dict(original, user_pools=[pool_rule("prefer_tls", tls, tcp, True), original["user_pools"][1]])
        assert json.loads(saved) == expected

        # Changing an endpoint revokes consent in the draft. Only exact removal affects the selected slot.
        session.send(UP + b"\r" + changed_tcp.encode("ascii") + b"\r")
        session.until(f"> TCP URL：{changed_tcp}", ZH_POOL_CONSENT_OFF)
        session.send(UP * 3 + b" " + UP + b"\rremove pool\r")
        session.until("> remove pool_", "必须至少保留一个", missing=(ZH_POOL_REVIEW,))
        session.send(ESCAPE)
        session.until("范围：用户矿池 2", "> 移除用户矿池：")
        session.send("\rREMOVE POOLà\r".encode("utf-8"))
        session.until(ZH_POOL_PRINTABLE_ASCII, "[Ctrl+C]", missing=(ZH_POOL_REVIEW,))
        session.send(ESCAPE)
        session.until("范围：用户矿池 2", "> 移除用户矿池：")
        session.send(b"\rREMOVE POOL\rv")
        session.until(ZH_POOL_REVIEW, "之后：已移除", changed_tcp, "明文许可：off", "捐赠 — 独立范围")
        assert preferences.read_bytes() == saved
        session.send(ESCAPE)
        session.until(ZH_POOL, missing=(ZH_POOL_REVIEW,))
        session.send(ESCAPE)
        session.until(ZH_POOL_LEAVE, "[D]", "[Esc]")
        session.send(b"d")
        session.until(ZH_SETTINGS)
        session.quit()
    assert preferences.read_bytes() == saved

    # Reopen the saved declaration under the explicit ASCII recovery path.
    with Session(cli, driver, config, ("--ascii-ui",), columns=120, rows=42) as session:
        open_pool(session, chinese=False)
        session.until("Mode: prefer_tls", "YES (Enter revokes)", missing=(ZH_POOL,))
        session.send(b"v")
        review = session.until("Review pool-security-preferences.json only", tls, tcp, "consent: YES")
        assert "plaintext consent: YES" in " ".join(review.split())
        session.quit(ascii_only=True)
    assert preferences.read_bytes() == saved
    assert_pool_isolated(preferences, preserved)


def check_narrow_pool_review(cli, driver, root, saved_language, saved_game):
    config, preferences, preserved = make_pool_fixture(root / "long pool endpoint", saved_language, saved_game)
    labels = ["".join(f"x{value:03}" for value in range(start, start + 13)) for start in (0, 13, 26, 39)]
    endpoint = f"stratum+ssl://{'.'.join(labels)}.test:8048"
    columns, rows = 40, 13
    end = "[End of TLS review]"
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_pool(session)
        session.send(DOWN + b" " + DOWN + b"\r" + endpoint[:110].encode("ascii"))
        assert_fits(session.until(endpoint[96:110] + "_", "[Ctrl+C]", join_rows=True), columns, rows)
        session.send(endpoint[110:].encode("ascii"))
        assert_fits(session.until(endpoint[-14:] + "_", "[Ctrl+C]", join_rows=True), columns, rows)
        session.send(b"\rv")
        screen = session.until("[Enter] 保存")
        pieces = {endpoint[begin:begin + 8] for begin in range(0, len(endpoint), 8)}
        seen = set()
        for _ in range(75):
            assert_fits(screen, columns, rows)
            visible = "".join(line.strip() for line in screen.splitlines())
            seen.update(piece for piece in pieces if piece in visible)
            if end in screen:
                break
            session.send(DOWN)
            screen = session.until("[Enter] 保存", changed_from=screen)
        else:
            raise AssertionError("narrow Pool Review never reached its end marker")
        assert seen == pieces, f"lost endpoint bytes in narrow Pool Review: {pieces - seen}"
        session.send(PAGE_UP)
        assert_fits(session.until("[Enter] 保存", missing=(end,), changed_from=screen), columns, rows)
        session.send(PAGE_DOWN * 2)
        assert_fits(session.until("[Enter] 保存", end), columns, rows)
        assert not preferences.exists(), "opening and scrolling Pool Review persisted the draft"
        if not driver:
            # A Review whose save control disappeared after a resize cannot authorize a save.
            for small_columns, small_rows, warning in (
                (columns, 8, "终端行数不足。"),
                (19, 24, "终端宽度不足。"),
            ):
                terminal = session.terminal
                terminal.resize(small_columns, small_rows)
                assert_fits(session.until(warning, missing=("[Enter] 保存", "[Enter] Save")), small_columns, small_rows)
                session.send(b"\r")
                # Observe another render while the terminal still has the small dimensions.
                previous = terminal.offset
                deadline = time.monotonic() + TIMEOUT
                while terminal.offset == previous and time.monotonic() < deadline:
                    terminal.screen()
                assert terminal.offset > previous
                assert not preferences.exists(), "the resize-only screen authorized a save"
                terminal.resize(columns, rows)
                assert_fits(session.until("[Enter] 保存", end), columns, rows)
        session.send(b"\r")
        session.until(ZH_POOL_SAVED, missing=(end,))
        session.quit()
    assert json.loads(preferences.read_bytes())["user_pools"] == [pool_rule("strict_tls", endpoint)]
    assert_pool_isolated(preferences, preserved)


def check_pool_migration(cli, driver, root, saved_language, saved_game, supervisor=None):
    running = supervisor is not None
    config, preferences, preserved = make_pool_fixture(
        root / ("running pool migration" if running else "idle pool migration"), saved_language, saved_game,
        configured_pool=HK_TCP if running else HK_TCP.replace(HK_HOST, "PRL-HK.Kryptex.NETWORK"),
        donation=not running,
    )
    original = pool_fixture_declarations()
    original_bytes = (" " + json.dumps(original) + "\n").encode("ascii")
    preferences.write_bytes(original_bytes)
    frozen = (
        "首个用户矿池传输: 明文 (端口 7048)",
        "首个用户矿池的有效策略: 明文",
        f"首个用户矿池主机（已冻结）: {HK_HOST}",
    ) if running else ("首个用户矿池传输: 未知",)
    flags = ("--fixture-kryptex-hk",) if running else ()
    with Session(cli, driver, config, flags, columns=120, rows=42, supervisor=supervisor) as session:
        if running:
            session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)
            session.send(b"s")
        open_pool(session)
        session.until(*frozen, "[M]", missing=("已验证 TLS (端口 8048)",))
        if not running:
            session.send(DOWN + b" m")
            session.until("保留未保存草稿", "模式：strict_tls", missing=(ZH_TLS_MIGRATION, "[M]"))
            assert preferences.read_bytes() == original_bytes
            session.send(ESCAPE)
            session.until(ZH_POOL_LEAVE)
            session.send(b"d")
            session.until(ZH_SETTINGS, "TLS / 明文连接声明")
            session.send(b"\r")
            session.until(ZH_POOL)

        session.send(b"m")
        session.until(ZH_TLS_MIGRATION, ZH_POOL_REVIEW, f"已配置来源: {HK_TCP}", f"拟用 TLS: {HK_TLS}",
                      "禁用明文回退", *frozen, "当前会话及其连接保持不变" if running else "捐赠已启用",
                      missing=("已验证 TLS (端口 8048)",))
        assert preferences.read_bytes() == original_bytes
        assert_pool_isolated(preferences, preserved)
        session.send(b"\r")
        session.until(ZH_POOL_SAVED, *frozen, "模式：strict_tls", f"TLS URL：{HK_TLS}",
                      missing=("已验证 TLS (端口 8048)",))
        saved = preferences.read_bytes()
        expected = dict(original, user_pools=[pool_rule("strict_tls", HK_TLS), original["user_pools"][1]])
        assert json.loads(saved) == expected
        session.send(b"m")
        session.until("保留已有首用户声明", *frozen, missing=(ZH_TLS_MIGRATION, "[M]"))
        assert preferences.read_bytes() == saved
        if running:
            session.send(ESCAPE)
            session.until(ZH_SETTINGS)
            session.send(ESCAPE)
            session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS, "明文（端口 7048）",
                          missing=("已验证 TLS（端口 8048）",))
        session.quit()
    assert preferences.read_bytes() == saved
    assert_pool_isolated(preferences, preserved)


def check_narrow_pool_migration(cli, driver, root, saved_language, saved_game):
    config, preferences, preserved = make_pool_fixture(
        root / "narrow pool migration", saved_language, saved_game, configured_pool=HK_TCP, donation=True,
    )
    columns, rows = 20, 12
    wait = "滚至末尾后保存。"
    save = "[Enter] 保存"
    end = "[End of TLS review]"
    with Session(cli, driver, config, columns=columns, rows=rows) as session:
        open_pool(session)
        session.send(b"m")
        screen = session.until(wait, missing=(save, end, "8048"))
        assert_fits(screen, columns, rows)
        session.send(b"\r" + DOWN)
        screen = session.until(wait, changed_from=screen, missing=(save, end))
        assert not preferences.exists()

        expected = {url[i:i + 6] for url in (HK_TCP, HK_TLS) for i in range(0, len(url), 6)}
        expected.update(("禁用明文回退", "捐赠已启用", "当前构建没有合格的捐赠 TLS 端点"))
        expected = {"".join(fragment.split()) for fragment in expected}
        seen = set()
        for _ in range(125):
            assert_fits(screen, columns, rows)
            visible = "".join(screen.split())
            seen.update(fragment for fragment in expected if fragment in visible)
            if save in screen:
                break
            session.send(PAGE_DOWN)
            screen = session.until(changed_from=screen)
        else:
            raise AssertionError("narrow TLS migration never reached its save control")
        assert end in screen
        assert seen == expected, f"migration rows missing before save: {expected - seen}"
        assert not preferences.exists()
        session.send(PAGE_UP + b"\r")
        session.until(wait, missing=(save, end))
        assert not preferences.exists()
        if driver:
            session.send(PAGE_DOWN)
        else:
            # One POSIX read can queue more keys than the controller dispatches before its next frame.
            session.send(DOWN * 40 + b"\r")
        session.until(save, end)
        if not driver:
            terminal = session.terminal
            previous = terminal.offset
            deadline = time.monotonic() + TIMEOUT
            while terminal.offset == previous and time.monotonic() < deadline:
                terminal.screen()
            assert terminal.offset > previous
            assert not preferences.exists(), "an earlier read batch authorized Save on the newly written end screen"
        session.send(b"\r")
        session.until("已保存矿池默认值")
        session.quit(chinese_ui=False)
    assert json.loads(preferences.read_bytes())["user_pools"] == [pool_rule("strict_tls", HK_TLS)]
    assert_pool_isolated(preferences, preserved)


def check_pool_conflict(cli, driver, root, saved_language, saved_game):
    config, preferences, preserved = make_pool_fixture(
        root / "pool migration conflict", saved_language, saved_game, configured_pool=HK_TCP,
    )
    original = json.dumps(pool_fixture_declarations()).encode("ascii")
    preferences.write_bytes(original)
    with Session(cli, driver, config, columns=120, rows=42) as session:
        open_pool(session)
        session.send(b"m")
        session.until(ZH_TLS_MIGRATION, HK_TLS)
        external = original + b"\n"
        preferences.write_bytes(external)
        session.send(b"\r")
        status = ("Preferences UNKNOWN - NOT Saved", "Private documents hidden")
        hidden = (HK_HOST, "schema_version", ZH_POOL_SAVED)
        session.until(*status, missing=hidden)
        assert preferences.read_bytes() == external

        # Restoring the original bytes and pressing Enter do not resubmit the consumed Save.
        preferences.write_bytes(original)
        session.send(b"m\r")
        session.until(*status, missing=hidden)
        assert preferences.read_bytes() == original
        session.send(ESCAPE)
        session.terminal.finish()
    assert preferences.read_bytes() == original
    assert_pool_isolated(preferences, preserved)


def check_dashboard(cli, driver, supervisor, root, saved):
    config, preferences = make_config(root / "dashboard")
    preferences.write_bytes(saved)
    with Session(cli, driver, config, columns=120, rows=42, supervisor=supervisor) as session:
        session.until(ZH_DASHBOARD_HARDWARE, "会话份额", "近期事件 - UTC", "数据延迟", "pearl.example:5500",
                      "[D] 详情", "[L] 日志", "[M] 主页", ZH_DASHBOARD_QUIT, ZH_DASHBOARD_SETTINGS)
        session.send(b"d")
        session.until(ZH_DASHBOARD_DETAILS, "重启次数", "RTX 5080 #0", "0000:01:00.0")
        session.send(b"l")
        log = session.until(ZH_DASHBOARD_LOG, DASHBOARD_LOG_LINE, "跟随中")
        assert DASHBOARD_LOG_LINE in (line.strip() for line in log.splitlines())
        session.send(PAGE_UP)
        session.until(ZH_DASHBOARD_LOG, "已暂停滚动", "[F] 跟随")
        session.send(b"f")
        session.until(ZH_DASHBOARD_LOG, DASHBOARD_LOG_LINE, "跟随中")
        session.send(b"m")
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)

        session.send(b"s")
        session.until(ZH_SETTINGS, "显示捐助链接 [ ]", missing=(DONATION_LINK,))
        session.send(b"\t" + DOWN * 3 + b" v")
        session.until("[Enter/F2] 保存", "显示捐助链接: 关闭 -> 开启")
        ui = preferences.parent / "ui-preferences.json"
        assert not ui.exists()
        session.send(b"\r")
        session.until(ZH_PRESENTATION_SAVED, "> 显示捐助链接 [x]")
        assert json.loads(ui.read_bytes())["show_donation_link"] is True
        session.send(ESCAPE)
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS, DONATION_LINK)
        session.send(b"s")
        session.open_language("> 语言 ID：zh-Hans", chinese=True)
        session.send(LEFT + b"v")
        session.until(ZH_REVIEW, "之后：en", "当前请求：zh-Hans")
        assert preferences.read_bytes() == saved
        session.send(b"\r")
        session.until(ZH_CURRENT, ZH_SAVED, "> 语言 ID：en")
        session.send(ESCAPE)
        session.until(ZH_SETTINGS)
        session.send(ESCAPE)
        session.until(ZH_DASHBOARD_HARDWARE, ZH_DASHBOARD_SETTINGS)
        session.send(b"s")
        session.until(ZH_SETTINGS, ZH_LANGUAGE + " [Enter]")
        session.send(b"\t\r")
        session.until(ZH_LANGUAGE, ZH_CURRENT, "> 语言 ID：en")
        session.quit()
    expected = json.loads(saved)
    expected["language"] = "en"
    new_bytes = preferences.read_bytes()
    assert json.loads(new_bytes) == expected

    with Session(cli, driver, config, columns=120, rows=42, supervisor=supervisor) as session:
        session.until("HARDWARE", "[S] Settings", "[Q] Quit")
        session.send(b"s")
        session.open_language("> Language ID: en", "Text order: logical", "Effective UI: en")
        session.quit(chinese_ui=False)
    assert preferences.read_bytes() == new_bytes

    preferences.write_bytes(saved)
    for columns, rows in ((32, 14), (40, 15), (60, 16)):
        with Session(cli, driver, config, ("--fixture-unicode-device",), columns=columns, rows=rows,
                     supervisor=supervisor) as session:
            main = ("会话时长", ZH_DASHBOARD_SETTINGS, ZH_DASHBOARD_QUIT)
            assert_fits(session.until(*main), columns, rows)
            session.send(PAGE_DOWN * 8)
            assert_fits(session.until(*main[1:], missing=(main[0],)), columns, rows)
            session.send(PAGE_UP * 8)
            assert_fits(session.until(*main), columns, rows)
            session.send(b"d")
            assert_fits(session.until("详情", UNICODE_DEVICE, ZH_DASHBOARD_QUIT), columns, rows)
            session.send(b"l")
            assert_fits(session.until(ZH_DASHBOARD_LOG, DASHBOARD_LOG_LINE, ZH_DASHBOARD_QUIT), columns, rows)
            session.send(b"m")
            assert_fits(session.until(*main), columns, rows)
            session.quit()
        assert preferences.read_bytes() == saved

    ascii_saved = json.dumps(dict(json.loads(saved), text_order="ascii")).encode("utf-8")
    fallback = [
        (("--ascii-ui",), saved, "logical", "ascii", "C.UTF-8"),
        ((), ascii_saved, "ascii", "ascii", "C.UTF-8"),
    ]
    if not driver:
        fallback.append(((), saved, "logical", "logical", "C"))
    for flags, stored, saved_order, requested_order, locale in fallback:
        preferences.write_bytes(stored)
        with Session(cli, driver, config, flags, columns=120, rows=42, locale=locale,
                     supervisor=supervisor) as session:
            session.until("HARDWARE", "[S] Settings", "[Q] Quit", missing=(ZH_DASHBOARD_HARDWARE,))
            session.send(b"d")
            session.until("DETAILS", "Last error:")
            session.send(b"l")
            session.until("WORKER OUTPUT (redacted)", DASHBOARD_LOG_LINE, "Following")
            session.send(b"s")
            session.open_language("> Language ID: zh-Hans", "Text order: " + saved_order, "Effective UI: en")
            session.send(b"v")
            session.until("Review language-preferences.json only", "Current request: " + requested_order)
            session.quit(chinese_ui=False)
        assert preferences.read_bytes() == stored


def main(cli, driver=None, supervisor=None, rejecting_helper=None):
    with tempfile.TemporaryDirectory(prefix="canary-native-language-") as directory:
        root = Path(directory)
        config, preferences = make_config(root / "ordinary settings")
        assert not preferences.exists()

        # A new settings process starts in legacy English. Save Chinese + logical through the normal controls.
        with Session(cli, driver, config) as session:
            session.open_language("> Language ID: en", "Format locale: en", "Text order: ascii")
            session.send(b" \t\t\t v")
            session.until("Review language-preferences.json only", "Before: en", "After: zh-Hans",
                          "Before: ascii", "After: logical")
            assert not preferences.exists()
            session.send(b"\r")
            session.until(EN_LANGUAGE, EN_SAVED, "> Text order: logical")
            saved = preferences.read_bytes()
            assert json.loads(saved) == {
                "schema_version": 1, "language": "zh-Hans", "formatting_locale": "en", "digits": "latin",
                "text_order": "logical", "direction": "auto", "ambiguous_cells": 1, "emoji_cells": 2, "grouping": True,
            }
            session.send(ESCAPE)
            session.until(EN_SETTINGS)
            session.quit(ascii_only=True)

        with Session(cli, driver, config) as session:
            session.open_language("> 语言 ID：zh-Hans", "格式区域：en", "文本顺序：逻辑顺序 (logical)", chinese=True)
            session.quit()
        assert preferences.read_bytes() == saved

        for flag, requested in (("--ascii-ui", "ascii"), ("--language=ar", "ar")):
            with Session(cli, driver, config, (flag,)) as session:
                session.open_language("> Language ID: zh-Hans", "Text order: logical")
                session.send(b"v")
                session.until("Review language-preferences.json only", "Current request: " + requested)
                session.quit(ascii_only=True)
            assert preferences.read_bytes() == saved

        if not driver:
            with Session(cli, driver, config, locale="C") as session:
                session.open_language("> Language ID: zh-Hans", "Text order: logical")
                session.quit(ascii_only=True)
            assert preferences.read_bytes() == saved

        for key, rejected in (("text_order", "visual"), ("direction", "rtl")):
            fallback_config, fallback_preferences = make_config(root / rejected)
            fallback_data = json.loads(saved)
            fallback_data[key] = rejected
            fallback_bytes = json.dumps(fallback_data).encode("utf-8")
            fallback_preferences.write_bytes(fallback_bytes)
            with Session(cli, driver, fallback_config) as session:
                session.open_language("> Language ID: zh-Hans", "Text order: " + fallback_data["text_order"],
                                      "Direction: " + fallback_data["direction"])
                session.quit(ascii_only=True)
            assert fallback_preferences.read_bytes() == fallback_bytes

        # Keep a localized focus marker and the review/save/leave controls usable at 40 x 13 cells.
        with Session(cli, driver, config, columns=40, rows=13) as session:
            assert_fits(session.until(ZH_SETTINGS), 40, 13)
            session.open_language("> 语言 ID：zh-Hans", chinese=True)
            session.send(b"\t" * 7)
            assert_fits(session.until(ZH_CURRENT, "> 分组："), 40, 13)
            session.send(b" v")
            assert_fits(session.until(ZH_REVIEW), 40, 13)
            session.send(PAGE_DOWN * 24)
            assert_fits(session.until(ZH_REVIEW, "[语言设置结束]"), 40, 13)
            session.send(PAGE_UP * 24)
            session.until(ZH_REVIEW, "之前：zh-Hans")
            session.send(ESCAPE)
            session.until(ZH_LANGUAGE, "> 分组：")
            session.send(ESCAPE)
            session.until("未保存的语言请求")
            session.send(b"d")
            session.until(ZH_SETTINGS)
            session.quit()
        assert preferences.read_bytes() == saved

        narrow_config, narrow_preferences = make_config(root / "wide ambiguous characters")
        narrow_data = json.loads(saved)
        narrow_data["ambiguous_cells"] = 2
        narrow_bytes = json.dumps(narrow_data).encode("utf-8")
        narrow_preferences.write_bytes(narrow_bytes)
        with Session(cli, driver, narrow_config, columns=32, rows=12) as session:
            session.open_language("> 语言 ID：zh-Hans", chinese=True)
            session.send(b" ")
            session.until(ZH_CURRENT, "> 语言 ID：zh-Hant")
            session.send(ESCAPE)
            assert_fits(session.until("未保存的语言请求", "[Esc]", "[D]"), 32, 12)
            session.send(ESCAPE)
            session.until(ZH_CURRENT, "> 语言 ID：zh-Hant")
            session.send(ESCAPE)
            session.until("未保存的语言请求", "[Esc]", "[D]")
            session.send(b"d")
            session.until(ZH_SETTINGS)
            session.quit()
        assert narrow_preferences.read_bytes() == narrow_bytes

        # A formatting override stays independent of the message language and is never copied into the draft.
        with Session(cli, driver, config, ("--format-locale=de-DE",)) as session:
            session.open_language("格式区域：en", chinese=True)
            session.send(b"\t v")
            session.until(ZH_REVIEW, "之前：en", "之后：zh-Hans", "当前请求：de-DE")
            assert preferences.read_bytes() == saved
            session.send(b"\r")
            session.until(ZH_CURRENT, ZH_SAVED, "> 格式区域：zh-Hans")
            session.quit()
        expected = json.loads(saved)
        expected["formatting_locale"] = "zh-Hans"
        assert json.loads(preferences.read_bytes()) == expected
        for name in ("ui-preferences.json", "runtime-preferences.json", "pool-security-preferences.json"):
            assert not (preferences.parent / name).exists(), f"language editor touched {name}"
        check_presentation(cli, driver, root, saved)
        game = check_game_settings(cli, driver, root, saved)
        check_game_conflict(cli, driver, root, saved, game)
        check_pool_declarations(cli, driver, root, saved, game)
        check_narrow_pool_review(cli, driver, root, saved, game)
        check_pool_migration(cli, driver, root, saved, game)
        check_narrow_pool_migration(cli, driver, root, saved, game)
        check_pool_conflict(cli, driver, root, saved, game)
        if rejecting_helper:
            check_presentation_refusal(cli, driver, rejecting_helper, root, saved)
        if supervisor:
            check_dashboard(cli, driver, supervisor, root, saved)
            check_dashboard_game_settings(cli, driver, supervisor, root, saved, game)
            check_pool_migration(cli, driver, root, saved, game, supervisor)

    terminal = "Windows ConPTY" if driver else "Linux PTY"
    dashboard = " and localized Dashboard navigation, narrow frames, log preservation, and S entry" if supervisor else ""
    print(f"{terminal}: language save/relaunch, ASCII recovery, unsupported presentation, narrow review/leave, "
          f"formatting isolation, display preference review and persistence, game preference review and persistence, "
          f"pool declaration review and persistence"
          f"{dashboard} passed")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions require non-optimized Python")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    if os.name == "nt":
        parser.add_argument("driver", type=Path)
    parser.add_argument("--supervisor", type=Path)
    parser.add_argument("--rejecting-preferences-helper", type=Path)
    parser.add_argument("--energy-runtime-cli", type=Path)
    parser.add_argument("--energy-runtime-supervisor", type=Path)
    parser.add_argument("--energy-authorization-fixture", type=Path)
    parser.add_argument("--energy-authorization-worker", type=Path)
    parser.add_argument("--installed-energy-runtime", action="store_true")
    parser.add_argument("--tariff-example", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--runtime-settings", action="store_true")
    mode.add_argument("--manual-reference-settings", action="store_true")
    mode.add_argument("--market-readiness", action="store_true")
    mode.add_argument("--electricity-settings", action="store_true")
    mode.add_argument("--tariff-declaration-settings", action="store_true")
    mode.add_argument("--whole-meter-comparison", action="store_true")
    mode.add_argument("--energy-authorization-settings", action="store_true")
    args = parser.parse_args()
    driver = getattr(args, "driver", None)
    entries = (args.cli.resolve(strict=True), driver.resolve(strict=True) if driver else None,
               args.supervisor.resolve(strict=True) if args.supervisor else None)
    if args.runtime_settings:
        runtime_settings(*entries)
    elif args.manual_reference_settings:
        manual_reference_settings(*entries)
    elif args.market_readiness:
        market_readiness(*entries)
    elif args.electricity_settings:
        electricity_settings(*entries)
    elif args.tariff_declaration_settings:
        if not args.tariff_example:
            parser.error("--tariff-declaration-settings requires --tariff-example")
        tariff_declaration_settings(*entries, args.tariff_example.resolve(strict=True))
    elif args.whole_meter_comparison:
        if not args.tariff_example:
            parser.error("--whole-meter-comparison requires --tariff-example")
        whole_meter_comparison(*entries, args.tariff_example.resolve(strict=True))
    elif args.energy_authorization_settings:
        if args.installed_energy_runtime and args.energy_runtime_cli:
            parser.error("--installed-energy-runtime uses the positional CLI")
        if args.energy_runtime_supervisor and not (args.energy_runtime_cli or args.installed_energy_runtime):
            parser.error("--energy-runtime-supervisor needs a capable runtime CLI")
        if bool(args.energy_authorization_fixture) != bool(args.energy_authorization_worker):
            parser.error("the authorization fixture and its worker are required together")
        paths = {
            "runtime": args.energy_runtime_cli,
            "runtime_supervisor": args.energy_runtime_supervisor,
            "fixture": args.energy_authorization_fixture,
            "worker": args.energy_authorization_worker,
        }
        energy_authorization_settings(entries[0], entries[1], installed_runtime=args.installed_energy_runtime,
                                      **{key: path.resolve(strict=True) if path else None for key, path in paths.items()})
    else:
        main(*entries, args.rejecting_preferences_helper.resolve(strict=True) if args.rejecting_preferences_helper else None)
