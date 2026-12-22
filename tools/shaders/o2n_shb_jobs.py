# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What the translator is asked to do: the extraction's table, one job per
shader (jobs.json), the input files of a batch, and what pass-through
geometry shaders must forward."""
import contextlib
import json
import os
import re
import struct

from o2n_shb_files import put_text, read_json

KEY = re.compile(r"[0-9a-f]{16}")
NVN2_STAGE_INDEX = {"vs": 0, "hs": 1, "ds": 2, "gs": 3, "ps": 4}
NVN2_STAGE_BANK = 25
SPH_SIZE = 0x50


class Parts:
    """The extraction's parts/ files, each opened once."""

    def __init__(self, extract):
        self.folder = os.path.join(extract, "parts")
        self.streams = {}

    def at(self, part, offset):
        stream = self.streams.get(part)
        if stream is None:
            stream = self.streams[part] = open(os.path.join(self.folder, part), "rb")
        stream.seek(offset)
        return stream

    def close(self):
        for stream in self.streams.values():
            stream.close()
        self.streams = {}


def load_extract(folder):
    """shaders.tsv as {key: (stage, part, offset, control size, code size)}."""
    table = {}
    with open(os.path.join(folder, "shaders.tsv")) as stream:
        for text in stream:
            cells = text.rstrip("\n").split("\t")
            if len(cells) >= 6 and cells[0] != "key":
                key, stage, part = cells[:3]
                table[key] = (stage, part) + tuple(int(c) for c in cells[3:6])
    return table


def wanted(opts, rows):
    """(keys to build, asked-for keys the extraction lacks), both sorted."""
    if not opts.keys:
        return sorted(rows), []
    asked = set()
    for listing in opts.keys:
        with open(listing) as stream:
            for fields in map(str.split, stream):
                if fields and KEY.fullmatch(fields[0]):
                    asked.add(fields[0])
    return sorted(asked & set(rows)), sorted(asked - set(rows))


def input_paths(job, folder):
    """Points a job's inputs into folder; "c1" only where the job has one."""
    job["code"] = os.path.join(folder, job["key"] + ".code")
    if "c1" in job:
        job["c1"] = os.path.join(folder, job["key"] + ".c1")
    return job


def geometry_fields(opts, job, control):
    """The viewport-relative flag and forwarded attributes of a geometry job."""
    geometry = job["stage"] == "gs"
    if geometry and len(control) > 0x5a and control[0x5a]:
        job["gs_viewport_relative"] = True
    else:
        job.pop("gs_viewport_relative", None)
    mask = opts.gs_masks.get(job["key"]) if geometry else None
    if mask is None:
        job.pop("gs_attributes", None)
    else:
        job["gs_attributes"] = [bit for bit in range(32) if (mask >> bit) & 1]


def compute_fields(control):
    """Thread group, memory sizes and c0 layout of a compute shader, from its
    NVN2 control section."""
    def word(offset, form="<I"):
        return struct.unpack_from(form, control, offset)[0]

    layout = [control[0xB1], control[0xB2], control[0xB3], word(0xBA, "<H"),
              control[0xA9] * 4, control[0xB4], control[0xB5], control[0xAA] * 4]
    return {"local": [word(0x58), word(0x5C), word(0x60)],
            "shared": (word(0x64) + 15) & ~15,
            "lmem": word(0x68),
            "nvn2_cs": layout}


def new_job(opts, key, stage, control, code_len):
    """The job of a shader the work folder has not seen. The c1 segment runs
    from the control word at +0x40 to the one at +0x44."""
    job = {"key": key, "stage": stage, "code": None}
    start, end = struct.unpack_from("<II", control, 0x40)
    if start < end <= code_len:
        job["c1"] = None
    input_paths(job, os.path.join(opts.work, "in"))
    if stage == "cs":
        job.update(compute_fields(control))
    else:
        job["stage_bank"] = NVN2_STAGE_BANK + NVN2_STAGE_INDEX[stage]
        geometry_fields(opts, job, control)
    return job


def save_jobs(opts, jobs, old=None):
    """Writes jobs.json: these jobs over the entries of `old`, by key."""
    every = dict(old) if old else {}
    for job in jobs:
        every[job["key"]] = job
    text = json.dumps([every[key] for key in sorted(every)])
    put_text(os.path.join(opts.work, "jobs.json"), text)


def make_jobs(opts, rows, keys):
    """A job for each key. A saved job is taken up as it is (with whatever
    retries added to it), its paths moved to this folder."""
    saved = read_json(os.path.join(opts.work, "jobs.json"))
    old = {}
    if isinstance(saved, list):
        old = {j["key"]: j for j in saved if isinstance(j, dict) and "key" in j}
    inputs = os.path.join(opts.work, "in")
    jobs = []
    with contextlib.closing(Parts(opts.extract)) as parts:
        for key in keys:
            stage, part, offset, control_len, code_len = rows[key]
            if key not in old:
                stream = parts.at(part, offset)
                control = stream.read(control_len)
                have = len(stream.read(code_len))
                jobs.append(new_job(opts, key, stage, control, have))
                continue
            job = input_paths(dict(old[key]), inputs)
            if job["stage"] == "gs":
                geometry_fields(opts, job, parts.at(part, offset).read(control_len))
            jobs.append(job)
    save_jobs(opts, jobs, old)
    return jobs


def write_inputs(opts, jobs):
    """Cuts in/<key>.code (instructions with their header) and in/<key>.c1
    (the shader's constants) out of the parts."""
    os.makedirs(os.path.join(opts.work, "in"), exist_ok=True)
    with contextlib.closing(Parts(opts.extract)) as parts:
        for job in jobs:
            _stage, part, offset, control_len, code_len = opts.rows[job["key"]]
            stream = parts.at(part, offset)
            control = stream.read(control_len)
            code = stream.read(code_len)
            length = struct.unpack_from("<I", control, 0x38)[0]
            start, end = struct.unpack_from("<II", control, 0x40)
            pieces = [("code", code[:length])]
            if "c1" in job:
                pieces.append(("c1", code[start:end]))
            for name, data in pieces:
                with open(job[name], "wb") as out:
                    out.write(data)


def drop_inputs(jobs):
    for job in jobs:
        for path in (job["code"], job.get("c1")):
            if path and os.path.exists(path):
                os.unlink(path)


def header_attributes(stage, header):
    """Bit per generic attribute a shader header marks: read by a pixel shader
    (a byte each from +0x18), else written (4 bits each from +0x36)."""
    mask = 0
    for index in range(32):
        if stage == "ps":
            used = header[0x18 + index]
        else:
            used = header[0x36 + index // 2] >> (4 * (index % 2)) & 15
        if used:
            mask |= 1 << index
    return mask


def gs_programs(opts, rows):
    """The attributes each pass-through geometry shader has to copy: those the
    stage ahead of it writes and the pixel shader reads, over all programs of
    programs.tsv. Returns ({key: mask}, programs counted), or ({}, None) for
    an extraction without that file."""
    listing = os.path.join(opts.extract, "programs.tsv")
    if not os.path.exists(listing):
        return {}, None
    masks, seen, programs = {}, {}, 0

    with contextlib.closing(Parts(opts.extract)) as parts:
        def header(key, size):
            _stage, part, offset, control_len, _code = rows[key]
            return parts.at(part, offset + control_len).read(size)

        def used(key):
            if key == "-" or key not in rows:
                return 0
            if key not in seen:
                seen[key] = header_attributes(rows[key][0], header(key, SPH_SIZE))
            return seen[key]

        with open(listing) as stream:
            for cells in map(str.split, stream):
                if len(cells) != 5 or cells[0] == "vs":
                    continue
                vertex, _hull, domain, geometry, pixel = cells
                if geometry == "-" or geometry not in rows:
                    continue
                if not struct.unpack("<I", header(geometry, 4))[0] & (1 << 24):
                    continue  # not a pass-through one
                programs += 1
                ahead = vertex if domain == "-" else domain
                masks[geometry] = masks.get(geometry, 0) | (used(ahead) & used(pixel))
    return masks, programs


def gs_stale(opts, jobs):
    """Geometry jobs whose GLSL was made with other geometry fields."""
    stale = []
    for job in (j for j in jobs if j["stage"] == "gs"):
        made = read_json(os.path.join(opts.work, "glsl", job["key"] + ".json"))
        if made is None:
            continue
        flag = "gs_viewport_relative"
        if (bool(made.get(flag)) != bool(job.get(flag)) or
                made.get("gs_attributes") != job.get("gs_attributes")):
            stale.append(job)
    return stale
