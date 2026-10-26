#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""递归准备同名标准 LRC，只读取音频，不覆盖已有歌词。

用法: python tools/prepare_lrc.py "C:\\Users\\Administrator\\Desktop\\音乐"
依赖: python -m pip install -r tools/requirements-lyrics.txt
"""

import argparse
import base64
from functools import lru_cache
import html
from collections import Counter
from dataclasses import dataclass
from datetime import datetime
import json
import math
import os
from pathlib import Path
import re
import sys
import time
import unicodedata
from urllib.error import HTTPError, URLError
from urllib.parse import urlencode
from urllib.request import Request, urlopen

API_ROOT = "https://lrclib.net/api"
USER_AGENT = "Pebby-Player-LRC/1.1 (https://github.com/ZeroOneLab/Pebby-Player)"
QQ_API = "https://u.y.qq.com/cgi-bin/musicu.fcg"
QQ_LYRIC_API = "https://i.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg"
QQ_HEADERS = {"Referer": "https://y.qq.com/", "User-Agent": "Mozilla/5.0 (compatible; Pebby-Player-LRC/1.1)"}
AUDIO_SUFFIXES = {".mp3", ".flac", ".m4a", ".ogg", ".opus", ".wav"}
DURATION_TOLERANCE = 2.0
TIMESTAMP = re.compile(r"\[(\d{1,5}):([0-5]\d)(?:\.(\d{1,3}))?\]")
METADATA = re.compile(r"\[([a-zA-Z]+):(.*)\]")


@dataclass
class Track:
    path: Path
    title: str
    artist: str
    album: str
    duration: float
    metadata_source: str


@lru_cache(maxsize=1)
def chinese_converter():
    from opencc import OpenCC
    return OpenCC("t2s")


def canonical(text):
    """比较时归一简繁/全半角/空白；保留 live/remix 等版本信息。"""
    text = chinese_converter().convert(text)
    return re.sub(r"\s+", "", unicodedata.normalize("NFKC", text).casefold())


def text_form(lrc):
    body = "\n".join(line[match.end():] for line in lrc.splitlines()
                     if (match := TIMESTAMP.match(line)))
    return "traditional-or-mixed" if chinese_converter().convert(body) != body else "simplified-compatible"


def read_track(path):
    from mutagen import File, MutagenError

    try:
        audio = File(path, easy=True)
    except MutagenError as exc:
        raise ValueError(f"读取音频失败: {exc}") from exc
    if audio is None:
        raise ValueError("无法识别音频格式")
    tags = audio.tags or {}

    def tag_text(*keys, multiple=False):
        for key in keys:
            values = tags.get(key)
            if not values:
                continue
            values = getattr(values, "text", values)
            if not isinstance(values, (list, tuple)):
                values = [values]
            values = [str(value).strip().strip("\x00") for value in values]
            values = [value for value in values if value]
            if values:
                return " / ".join(values) if multiple else values[0]
        return ""

    title = tag_text("title", "TIT2")
    artist = tag_text("artist", "TPE1", multiple=True)
    album = tag_text("album", "TALB")
    source = "tags" if title and artist else "tags+filename"
    # 只接受有明确分隔符的“歌手 - 歌名”，不猜测普通空格的含义。
    parts = re.split(r"\s+[-–—]\s+", path.stem, maxsplit=1)
    if len(parts) == 2 and all(part.strip() for part in parts):
        if not title:
            title = parts[1].strip()
        if not artist:
            artist = parts[0].strip()
    title = title or path.stem
    duration = float(audio.info.length)
    if not math.isfinite(duration) or duration <= 0:
        raise ValueError("音频时长无效，不能可靠校验歌词版本")
    return Track(path, title, artist, album, duration, source)


def fetch_json(endpoint, params, timeout, body=None, headers=None):
    url = endpoint if endpoint.startswith("https://") else API_ROOT + endpoint
    if params:
        url += "?" + urlencode(params)
    request_headers = {"User-Agent": USER_AGENT, "Accept": "application/json"}
    request_headers.update(headers or {})
    data = None
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        request_headers["Content-Type"] = "application/json"
    for attempt in range(2):
        time.sleep(0.3 if attempt == 0 else 1.0)
        request = Request(url, data=data, headers=request_headers)
        try:
            with urlopen(request, timeout=timeout) as response:
                payload = response.read(4 * 1024 * 1024 + 1)
            if len(payload) > 4 * 1024 * 1024:
                raise ValueError("歌词服务响应超过 4 MiB")
            return json.loads(payload.decode("utf-8-sig"))
        except HTTPError as exc:
            if exc.code == 404:
                return None
            if attempt == 0 and (exc.code == 429 or 500 <= exc.code < 600):
                continue
            raise
        except (URLError, TimeoutError):
            if attempt:
                raise
    raise RuntimeError("歌词服务请求未完成")


def candidate_info(record, track):
    if not isinstance(record, dict):
        raise ValueError("歌词服务返回了无效的候选记录")
    provider = record.get("provider", "lrclib")
    record_id = record.get("id")
    if provider == "qq":
        if not isinstance(record_id, str) or not re.fullmatch(r"[A-Za-z0-9]{1,64}", record_id):
            raise ValueError("QQ 音乐返回了无效的 songmid")
        url = f"https://y.qq.com/n/ryqq/songDetail/{record_id}"
    elif provider == "lrclib" and type(record_id) is int and record_id > 0:
        url = f"{API_ROOT}/get/{record_id}"
    else:
        raise ValueError("歌词服务返回了无效的来源或记录 ID")
    for field in ("trackName", "artistName", "albumName"):
        if not isinstance(record.get(field), str):
            raise ValueError(f"歌词服务字段 {field} 无效")
    duration = float(record.get("duration", 0))
    if not math.isfinite(duration) or duration <= 0:
        raise ValueError("候选时长无效")
    synced = record.get("syncedLyrics")
    if synced is not None and not isinstance(synced, str):
        raise ValueError("同步歌词字段无效")
    reasons = []
    if canonical(record["trackName"]) != canonical(track.title):
        reasons.append("歌名不一致（保留版本后缀）")
    if canonical(record["artistName"]) != canonical(track.artist):
        reasons.append("歌手不一致")
    delta = abs(duration - track.duration)
    if delta > DURATION_TOLERANCE:
        reasons.append("时长差超过 2 秒")
    return {
        "provider": provider, "id": record_id, "title": record["trackName"],
        "artist": record["artistName"], "album": record["albumName"],
        "duration": duration, "duration_delta": round(delta, 6),
        "album_match": bool(track.album and canonical(track.album) == canonical(record["albumName"])),
        "has_synced": bool(synced and synced.strip()),
        "instrumental": bool(record.get("instrumental")), "rejected": reasons, "url": url,
    }


def qq_search(track, timeout):
    body = {
        "comm": {"ct": "19", "cv": "1859", "uin": "0"},
        "req": {"module": "music.search.SearchCgiService", "method": "DoSearchForQQMusicDesktop",
                "param": {"grp": 1, "num_per_page": 10, "page_num": 1, "search_type": 0,
                          "query": chinese_converter().convert(f"{track.artist} {track.title}")}},
    }
    data = fetch_json(QQ_API, {}, timeout, body=body, headers=QQ_HEADERS)
    if not isinstance(data, dict) or data.get("code") != 0:
        raise ValueError("QQ 搜索响应失败或格式改变")
    response = data.get("req", {})
    if not isinstance(response, dict) or response.get("code") != 0:
        raise ValueError("QQ 搜索业务错误或响应格式改变")
    for field in ("data", "body", "song"):
        response = response.get(field)
        if not isinstance(response, dict):
            raise ValueError("QQ 搜索数据结构改变")
    songs = response.get("list")
    if not isinstance(songs, list):
        raise ValueError("QQ 搜索没有返回歌曲列表，可能接口已变动")
    records = []
    for song in songs:
        records.append({
            "provider": "qq", "id": song["mid"], "trackName": html.unescape(song["title"]),
            "artistName": " / ".join(html.unescape(singer["name"]) for singer in song["singer"]),
            "albumName": html.unescape(song["album"]["name"]), "duration": song["interval"],
            "syncedLyrics": None, "instrumental": False,
        })
    return records


def qq_lyrics(songmid, timeout):
    data = fetch_json(QQ_LYRIC_API, {"songmid": songmid, "g_tk": 5381, "format": "json",
                      "inCharset": "utf8", "outCharset": "utf-8", "nobase64": 1}, timeout, headers=QQ_HEADERS)
    if not isinstance(data, dict) or data.get("retcode") != 0 or data.get("code", 0) != 0:
        raise ValueError("QQ 歌词响应失败，可能无歌词或接口已变动")
    lyric = data.get("lyric") or ""
    if not isinstance(lyric, str):
        raise ValueError("QQ 歌词字段无效")
    lyric = html.unescape(lyric)
    # nobase64=1 正常返回明文；兼容仍返回 Base64 的响应，不处理加密逐字歌词。
    if lyric and "[" not in lyric:
        try:
            lyric = base64.b64decode(lyric, validate=True).decode("utf-8")
        except (ValueError, UnicodeDecodeError):
            raise ValueError("QQ 未返回可识别的明文 LRC") from None
    return lyric


def normalize_lrc(lyrics, track):
    """展开多时间标签、保留空行/offset，既不猜时间也不补结束时间。"""
    rows = []
    offset = None
    for number, line in enumerate(lyrics.lstrip("\ufeff").splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        timestamps = []
        pos = 0
        while match := TIMESTAMP.match(line, pos):
            minutes, seconds, fraction = match.groups()
            milliseconds = (int(minutes) * 60 + int(seconds)) * 1000
            milliseconds += int((fraction or "").ljust(3, "0"))
            timestamps.append(milliseconds)
            pos = match.end()
        if timestamps:
            text = line[pos:].strip()
            if any(ord(char) < 32 and char != "\t" for char in text):
                raise ValueError(f"第 {number} 行含控制字符")
            rows.extend((stamp, text) for stamp in timestamps)
            continue
        metadata = METADATA.fullmatch(line)
        if metadata:
            key, value = metadata.groups()
            if key.casefold() == "offset":
                if not re.fullmatch(r"[+-]?\d+", value.strip()):
                    raise ValueError("offset 不是整数毫秒")
                value = int(value)
                if offset is not None and offset != value:
                    raise ValueError("存在相互冲突的 offset")
                offset = value
            continue
        raise ValueError(f"第 {number} 行不是标准时间行或元数据，拒绝生成不完整歌词")
    if len({stamp for stamp, text in rows if text}) < 2:
        raise ValueError("没有至少两个不同时间点的非空歌词行（可能是未同步占位文本）")
    # offset 按标准标签原样保留；检查允许其声明的整体偏移，不擅自重做时间轴。
    if max(stamp for stamp, _ in rows) > track.duration * 1000 + abs(offset or 0) + 2000:
        raise ValueError("歌词时间戳超过音频时长，可能匹配到了其他版本")

    def safe_header(text):
        return "".join(char for char in text if ord(char) >= 32).replace("[", "(").replace("]", ")")

    output = [f"[ti:{safe_header(track.title)}]", f"[ar:{safe_header(track.artist)}]"]
    if track.album:
        output.append(f"[al:{safe_header(track.album)}]")
    if offset is not None:
        output.append(f"[offset:{offset}]")
    rows.sort(key=lambda row: row[0])
    for stamp, text in rows:
        minutes, remainder = divmod(stamp, 60000)
        seconds, milliseconds = divmod(remainder, 1000)
        output.append(f"[{minutes:02d}:{seconds:02d}.{milliseconds:03d}]{text}")
    return "\n".join(output) + "\n", len(rows)


def find_lyrics(track, timeout, source="auto"):
    """正确匹配优先；合格结果中先简体兼容，再 QQ、专辑、时长。"""
    details = {"candidates": [], "warnings": [], "sources": {}}
    eligible = []
    network_failed = False

    def add_record(record, method):
        info = candidate_info(record, track)
        key = (info["provider"], info["id"])
        if any((item["provider"], item["id"]) == key for item in details["candidates"]):
            return
        info["match_method"] = method
        details["candidates"].append(info)
        if info["rejected"]:
            return
        if info["provider"] == "qq":
            record["syncedLyrics"] = qq_lyrics(info["id"], timeout)
            info["has_synced"] = bool(record["syncedLyrics"].strip())
        if not info["has_synced"] or info["instrumental"]:
            return
        try:
            text, count = normalize_lrc(record["syncedLyrics"], track)
        except ValueError as exc:
            info["invalid_lrc"] = str(exc)
            details["warnings"].append(f"{info['provider']} {info['id']}: {exc}")
            return
        info["text_form"] = text_form(text)
        eligible.append((info, text, count))

    def add_safely(record, method):
        nonlocal network_failed
        try:
            add_record(record, method)
        except (OSError, ValueError, TypeError, KeyError) as exc:
            network_failed = True
            details["warnings"].append(f"{method} 候选处理失败: {exc}")

    if source in {"auto", "qq"}:
        try:
            records = qq_search(track, timeout)
            for record in records:
                add_safely(record, "qq-search")
            details["sources"]["qq"] = "queried"
        except (OSError, ValueError, TypeError, KeyError) as exc:
            network_failed = True
            details["sources"]["qq"] = "error"
            details["warnings"].append(f"QQ 查询失败: {exc}")
    # 已有正确匹配的 QQ 简体兼容结果时无需继续请求；只有繁体则查询兜底来源。
    qq_simplified = any(info["provider"] == "qq" and info["text_form"] == "simplified-compatible"
                        for info, _, _ in eligible)
    if source == "lrclib" or (source == "auto" and not qq_simplified):
        exact_simplified = False
        if track.album:
            try:
                exact = fetch_json("/get", {"track_name": track.title, "artist_name": track.artist,
                                   "album_name": track.album, "duration": round(track.duration)}, timeout)
                if exact is not None:
                    add_safely(exact, "lrclib-get")
                exact_simplified = any(info["provider"] == "lrclib" and info["album_match"] and
                                       info["text_form"] == "simplified-compatible" for info, _, _ in eligible)
            except (OSError, ValueError, TypeError, KeyError) as exc:
                network_failed = True
                details["warnings"].append(f"LRCLIB 精确查询失败，尝试搜索: {exc}")
        if not exact_simplified:
            try:
                records = fetch_json("/search", {"track_name": track.title, "artist_name": track.artist}, timeout)
                if not isinstance(records, list):
                    raise ValueError("返回的不是候选列表")
                for record in records:
                    add_safely(record, "lrclib-search")
                details["sources"]["lrclib"] = "queried"
            except (OSError, ValueError, TypeError, KeyError) as exc:
                network_failed = True
                details["sources"]["lrclib"] = "error"
                details["warnings"].append(f"LRCLIB 搜索失败: {exc}")
        else:
            details["sources"]["lrclib"] = "queried"
    if not eligible:
        matching = [item for item in details["candidates"] if not item["rejected"]]
        if network_failed:
            return "network_error", "未取得可用同步歌词，且有来源请求/响应失败；详见警告", None, details
        if any(item.get("invalid_lrc") for item in matching):
            return "invalid_lrc", "匹配候选的同步歌词不合法，未写入", None, details
        if matching:
            status = "instrumental" if all(item["instrumental"] for item in matching) else "no_synced"
            return status, "匹配候选被标记为纯音乐或没有同步歌词；不生成时间轴", None, details
        return "no_match", "没有同时满足歌名、歌手及 2 秒时长差的候选", None, details
    eligible.sort(key=lambda item: (item[0]["text_form"] != "simplified-compatible",
                  item[0]["provider"] != "qq", not item[0]["album_match"],
                  item[0]["duration_delta"], str(item[0]["id"])))
    best, text, count = eligible[0]
    for other, other_text, _ in eligible[1:]:
        if (other["provider"] == best["provider"] and other["text_form"] == best["text_form"] and
                other["album_match"] == best["album_match"] and
                other["duration_delta"] - best["duration_delta"] <= 0.1 and other_text != text):
            return "ambiguous", "存在近似同分但时间轴/文本不同的候选，请查看报告，未自动写入", None, details
    details.update(selected=best, match_method=best["match_method"], line_count=count)
    form = "原文简体兼容" if best["text_form"] == "simplified-compatible" else "原文含繁体字，作为兜底保留"
    return "matched", f"{best['provider']} 匹配；{form}；请试听确认版本和偏移", text, details


def existing_lrc(audio_path):
    name = audio_path.with_suffix(".lrc").name.casefold()
    return next((item for item in audio_path.parent.iterdir() if item.name.casefold() == name), None)


def write_exclusive(path, payload):
    # x 模式避免检查后出现新文件时覆盖；磁盘满或中断时清掉本次创建的半文件。
    stream = path.open("xb")
    try:
        with stream:
            stream.write(payload)
    except BaseException:
        path.unlink()
        raise


def process_file(path, encoding, dry_run, timeout, source="auto", simplify=False):
    result = {"audio": str(path), "lrc": str(path.with_suffix(".lrc")), "encoding": encoding}
    try:
        existing = existing_lrc(path)
        if existing is not None:
            result.update(status="exists", message="已有同名 LRC，保留且不联网", lrc=str(existing))
            return result
        track = read_track(path)
        result["local"] = {"title": track.title, "artist": track.artist, "album": track.album,
                           "duration": track.duration, "metadata_source": track.metadata_source}
        if not track.artist:
            result.update(status="missing_metadata", message="缺少歌手标签，文件名也不是“歌手 - 歌名”；请补标签后重试")
            return result
        status, message, text, details = find_lyrics(track, timeout, source)
        result.update(details, status=status, message=message)
        if text is None:
            return result
        result["text_processing"] = "original"
        if simplify:
            converted = chinese_converter().convert(text)
            if converted != text:
                result["text_processing"] = "traditional-to-simplified"
                result["message"] += "；已按选项繁转简（保留原时间戳）"
            text = converted
        try:
            payload = text.encode(encoding, errors="strict")
        except UnicodeEncodeError as exc:
            result.update(status="encoding_error", message=f"歌词无法无损编码为 {encoding}，请使用 UTF-8: {exc}")
            return result
        if dry_run:
            result.update(status="dry_run", message=result["message"] + "；预览未写文件")
            return result
        try:
            write_exclusive(path.with_suffix(".lrc"), payload)
        except FileExistsError:
            result.update(status="exists", message="写入前已出现 LRC，保留且不覆盖")
            return result
        result.update(status="saved")
    except (OSError, ValueError, TypeError, KeyError) as exc:
        result.update(status="error", message=f"处理失败: {type(exc).__name__}: {exc}")
    return result


def scan_audio(root, errors):
    if root.is_file():
        return [root] if root.suffix.casefold() in AUDIO_SUFFIXES else []
    files = []
    for directory, dirs, names in os.walk(root, onerror=lambda exc: errors.append(str(exc)), followlinks=False):
        dirs[:] = sorted(name for name in dirs if not (Path(directory) / name).is_symlink())
        for name in sorted(names):
            path = Path(directory) / name
            if path.suffix.casefold() in AUDIO_SUFFIXES and not path.is_symlink():
                files.append(path)
    return files


def positive_timeout(value):
    value = float(value)
    if not math.isfinite(value) or value <= 0:
        raise argparse.ArgumentTypeError("超时必须是正数秒")
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("root", nargs="?", type=Path, default=Path.home() / "Desktop" / "音乐", help="音乐目录或单个音频文件")
    parser.add_argument("--encoding", choices=("utf-8", "gbk"), default="utf-8", help="输出编码，默认 UTF-8 无 BOM")
    parser.add_argument("--source", choices=("auto", "qq", "lrclib"), default="auto", help="默认 QQ 优先、LRCLIB 兜底，合格歌词简体优先")
    parser.add_argument("--simplify", action="store_true", help="选择后将文字繁转简；默认保留来源原文")
    parser.add_argument("--dry-run", action="store_true", help="查询并校验，但不写 LRC")
    parser.add_argument("--report", type=Path, help="可选的 UTF-8 JSON 结果报告（不含歌词正文）")
    parser.add_argument("--timeout", type=positive_timeout, default=15, help="单次请求超时秒数，默认 15")
    args = parser.parse_args()
    root = args.root.expanduser().resolve()
    if not root.exists():
        parser.error(f"路径不存在: {root}")
    try:
        from mutagen import File
        chinese_converter()
    except ImportError:
        parser.error("缺少 Mutagen/OpenCC，请双击 tools/prepare_lrc.cmd，或运行: python -m pip install -r tools/requirements-lyrics.txt")
    errors = []
    files = scan_audio(root, errors)
    print(f"扫描: {root}\n音频: {len(files)} 个；编码: {args.encoding}；已有 LRC 不覆盖")
    results = []
    try:
        for path in files:
            result = process_file(path, args.encoding, args.dry_run, args.timeout, args.source, args.simplify)
            results.append(result)
            print(f"[{result['status']}] {path.name}: {result['message']}")
            selected = result.get("selected")
            if selected:
                print(f"  {selected['provider']} ID={selected['id']} | {selected['artist']} - {selected['title']} | 专辑={selected['album']} | 时长差={selected['duration_delta']:.3f}s | {result['line_count']} 行")
            for warning in result.get("warnings", []):
                print(f"  警告: {warning}")
    except KeyboardInterrupt:
        errors.append("用户中断；已完成文件保留，未完成文件不视为成功")
    for error in errors:
        print(f"[error] {error}", file=sys.stderr)
    summary = dict(Counter(result["status"] for result in results))
    print("汇总: " + (", ".join(f"{status}={count}" for status, count in summary.items()) or "无音频文件"))
    if args.report:
        report = {"created_at": datetime.now().astimezone().isoformat(), "root": str(root),
                  "encoding": args.encoding, "source": args.source, "simplify": args.simplify,
                  "dry_run": args.dry_run, "summary": summary,
                  "scan_errors": errors, "results": results}
        try:
            args.report.parent.mkdir(parents=True, exist_ok=True)
            # 报告也不覆盖已有文件，避免误把音频或现有 LRC 路径当成报告输出。
            write_exclusive(args.report, (json.dumps(report, ensure_ascii=False, indent=2) + "\n").encode("utf-8"))
            print(f"报告: {args.report.resolve()}")
        except OSError as exc:
            print(f"[error] 报告写入失败: {exc}", file=sys.stderr)
            return 2
    if errors:
        return 2
    return 1 if any(result["status"] not in {"saved", "exists", "dry_run"} for result in results) else 0


if __name__ == "__main__":
    sys.exit(main())
