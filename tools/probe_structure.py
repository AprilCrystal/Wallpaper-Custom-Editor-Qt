"""Read-only probe of local Wallpaper Engine scene packages. Emit JSON statistics only."""
import argparse
import ctypes
import io
import json
import struct
from collections import Counter, defaultdict
from decimal import Decimal
from pathlib import Path, PurePosixPath

SCENE = "scene.json"
MAX_BLOCK = 256 * 1024 * 1024
U32 = struct.Struct("<I")
PAIR = struct.Struct("<II")
MIP = struct.Struct("<IIIII")
BCN = {4: 3, 6: 2, 7: 1}


def require(condition, what):
    if not condition:
        raise ValueError(what)


def take(stream, n):
    data = stream.read(n)
    require(len(data) == n, "short read")
    return data


def string(stream):
    size, = U32.unpack(take(stream, 4))
    require(0 < size <= 65536, "invalid string length")
    return take(stream, size).decode("utf-8")


def index(stream, size):
    stream.seek(0)
    version = string(stream)
    count, = U32.unpack(take(stream, 4))
    require(version.startswith("PKGV") and 0 < count < 100000, "unsupported header")
    entries = {}
    names = set()
    cursor = 0
    for _ in range(count):
        name = string(stream)
        offset, length = PAIR.unpack(take(stream, 8))
        require(name.casefold() not in names and offset == cursor, "duplicate or non-contiguous index")
        names.add(name.casefold())
        entries[name] = (offset, length)
        cursor += length
    base = stream.tell()
    require(base + cursor == size and SCENE in entries, "unexpected payload size or missing scene")
    return version, base, entries


def put_string(out, s):
    b = s.encode("utf-8")
    out.write(U32.pack(len(b)))
    out.write(b)


def same_bytes(a, b, length):
    while length:
        n = min(1024 * 1024, length)
        require(take(a, n) == take(b, n), "byte comparison failed")
        length -= n


def roundtrip(source, version, base, entries, patch=None):
    """Rebuild the directory and stream payloads from the original file into RAM."""
    with io.BytesIO() as out:
        put_string(out, version)
        out.write(U32.pack(len(entries)))
        cursor = 0
        for name, (_, length) in entries.items():
            if name == SCENE and patch is not None:
                length = len(patch)
            put_string(out, name)
            out.write(PAIR.pack(cursor, length))
            cursor += length
        for name, (offset, length) in entries.items():
            if name == SCENE and patch is not None:
                out.write(patch)
                continue
            source.seek(base + offset)
            while length:
                n = min(1024 * 1024, length)
                out.write(take(source, n))
                length -= n
        total = out.tell()
        if patch is None:
            require(total == source.seek(0, 2), "rebuilt size changed")
            source.seek(0)
            out.seek(0)
            same_bytes(source, out, total)
            return
        tag, start, rebuilt = index(out, total)
        require(tag == version and list(entries) == list(rebuilt), "changed version or file order")
        shifted = 0
        for name, (offset, length) in entries.items():
            off2, len2 = rebuilt[name]
            out.seek(start + off2)
            if name == SCENE:
                raw = take(out, len2)
                require(raw == patch and json.loads(raw) == json.loads(patch), "wrong edited scene")
            else:
                require(len2 == length, "resource length changed")
                source.seek(base + offset)
                same_bytes(source, out, length)
                shifted += int(off2 != offset)
        return shifted


def member_span(text, pos, key):
    """Find one direct JSON member or array item by parsing over its siblings."""
    decoder = json.JSONDecoder()

    def skip(i):
        while text[i].isspace():
            i += 1
        return i

    is_dict = text[pos] == "{"
    require(is_dict or text[pos] == "[", "expected a container")
    pos = skip(pos + 1)
    n = 0
    while text[pos] not in "]}":
        if is_dict:
            name, pos = decoder.raw_decode(text, pos)
            pos = skip(pos)
            require(text[pos] == ":", "expected colon")
            pos = skip(pos + 1)
        else:
            name = n
        _, end = decoder.raw_decode(text, pos)
        if name == key:
            return pos, end
        pos = skip(end)
        if text[pos] != ",":
            break
        pos = skip(pos + 1)
        n += 1
    raise KeyError(key)


def move_one(raw, item):
    # Change one literal X by 1. Trailing decimal zeros make the token longer.
    source = raw.decode("utf-8")
    pos = len(source) - len(source.lstrip())
    for key in ("objects", item, "origin"):
        pos, end = member_span(source, pos, key)
    old = json.loads(source[pos:end])
    x, y, z = old.split()
    new_x = format(Decimal(x) + 1, "f")
    if "." not in new_x:
        new_x += "."
    new_x += "0" * max(1, len(x) + 2 - len(new_x))
    value = " ".join((new_x, y, z))
    patched = (source[:pos] + json.dumps(value) + source[end:]).encode("utf-8")
    expected = json.loads(raw)
    expected["objects"][item]["origin"] = value
    require(len(patched) != len(raw) and json.loads(patched) == expected, "patch not isolated")
    return patched


def check_visibility(raw, layers, stats):
    """Test one bound property per eligible scene without replacing the wrapper."""
    for item, obj in enumerate(layers):
        visible = obj.get("visible")
        if not isinstance(visible, dict) or not isinstance(visible.get("value"), bool):
            continue
        text = raw.decode("utf-8")
        pos = len(text) - len(text.lstrip())
        for key in ("objects", item, "visible", "value"):
            pos, end = member_span(text, pos, key)
        value = not visible["value"]
        modified = text[:pos] + json.dumps(value) + text[end:]
        expected = json.loads(raw)
        expected["objects"][item]["visible"]["value"] = value
        require(json.loads(modified) == expected, "visibility binding changed")
        stats["totals"]["visibility_patch_scenes"] += 1
        return


def lz4_reader(path):
    lib = ctypes.CDLL(str(path.resolve(strict=True)))
    func = lib.LZ4_decompress_safe
    func.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
    func.restype = ctypes.c_int

    def unpack(data, size):
        require(0 < size <= MAX_BLOCK, "bad expanded size")
        buf = ctypes.create_string_buffer(size)
        require(func(data, buf, len(data), size) == size, "LZ4 size mismatch")
        return buf.raw
    return unpack


def check_pixels(codec, fmt, data, w, h):
    # Keep the independent PKG index and scene helpers usable without media libraries.
    from PIL import Image

    if codec == "MP4":
        import av

        # Restrict demuxing to an in-memory MP4. Do not play or export media.
        with av.open(io.BytesIO(data), format="mov", options={"protocol_whitelist": "pipe"}) as clip:
            video = clip.streams.video[0]
            frame = next(clip.decode(video=0))
            require(frame.width > 0 and frame.height > 0, "empty frame")
            return video.codec_context.name, (frame.width, frame.height)
    if codec in ("JPEG", "PNG"):
        with Image.open(io.BytesIO(data), formats=(codec,)) as im:
            require(im.size == (w, h), "embedded image size mismatch")
            im.load()
    elif fmt in BCN:
        Image.frombytes("RGBA", (w, h), data, "bcn", (BCN[fmt],))
    else:
        # Check byte layout; channel meaning is shader-dependent.
        Image.frombytes({0: "RGBA", 8: "LA", 9: "L"}[fmt], (w, h), data)
    return None


def texture(f, length, unpack, stats):
    end = f.tell() + length
    require(take(f, 18) == b"TEXV0005\0TEXI0001\0", "unsupported TEX header")
    fmt, flags, tw, th, iw, ih, _ = struct.unpack("<7I", take(f, 28))
    layout = take(f, 9)
    require(layout in (b"TEXB0003\0", b"TEXB0004\0"), "unsupported TEXB header")
    count, kind = struct.unpack("<Ii", take(f, 8))
    if layout == b"TEXB0004\0":
        stats["tex4_extra"][str(U32.unpack(take(f, 4))[0])] += 1
    codec = "MP4" if flags & 32 else {2: "JPEG", 13: "PNG", -1: f"raw_{fmt}"}[kind]
    stats["tex_layout"][layout[:8].decode()] += 1
    stats["tex_format"][str(fmt)] += 1
    stats["tex_payload"][codec] += 1
    stats["tex_flags"][str(flags)] += 1
    stats["tex_images"][str(count)] += 1
    stats["tex_dims"]["unequal" if (tw, th) != (iw, ih) else "same"] += 1
    require(1 <= count <= 1024, "unexpected image count")
    for _ in range(count):
        levels, = U32.unpack(take(f, 4))
        require(1 <= levels <= 32, "invalid mip count")
        for level in range(levels):
            w, h, compressed, target, size = MIP.unpack(take(f, 20))
            require(0 < w * h <= MAX_BLOCK // 4 and 0 < size <= MAX_BLOCK and
                    f.tell() + size <= end and compressed in (0, 1), "invalid mip")
            data = take(f, size)
            if compressed:
                data = unpack(data, target)
            else:
                stats["plain_block_target"]["nonzero" if target else "zero"] += 1
            stats["blocks"]["lz4" if compressed else "plain"] += 1
            if codec.startswith("raw"):
                if fmt in BCN:
                    expected = ((w + 3) // 4) * ((h + 3) // 4) * (8 if fmt == 7 else 16)
                else:
                    expected = w * h * {0: 4, 8: 2, 9: 1}[fmt]
                require(len(data) == expected, "unexpected block size")
            if level == 0:
                if codec == "MP4":
                    require(data[4:8] == b"ftyp", "missing video signature")
                result = check_pixels(codec, fmt, data, w, h)
                if result:
                    vcodec, dim = result
                    stats["video_codec"][vcodec] += 1
                    stats["video_dims"]["same" if dim == (w, h) else "unequal"] += 1
                stats["top_levels_checked"][codec] += 1
    if f.tell() != end:
        require(take(f, 9) == b"TEXS0003\0", "unknown TEX trailer")
        frames, fw, fh = struct.unpack("<3I", take(f, 12))
        require(f.tell() + frames * 32 == end, "unexpected TEXS size")
        for _ in range(frames):
            sheet, duration, x, y, ux, uy, vx, vy = struct.unpack("<I7f", take(f, 32))
            require(sheet < count, "bad sheet index")
            require(uy == vx == 0 and abs(ux) == fw and abs(vy) == fh, "unusual sprite axes")
            stats["sprites"]["zero_duration_records"] += int(duration == 0)
        stats["sprites"]["files"] += 1
        stats["sprites"]["frames"] += frames
    require(f.tell() == end, "texture length mismatch")
    return codec, bool(flags & 4)


def inspect(path, stats, unpack):
    size = path.stat().st_size
    docs, textures = {}, {}
    with path.open("rb") as f:
        version, base, entries = index(f, size)
        stats["versions"][version] += 1
        stats["totals"]["bytes"] += size
        for name, (offset, length) in entries.items():
            f.seek(base + offset)
            ext = PurePosixPath(name).suffix
            stats["extensions"][ext] += 1
            stats["totals"]["non_ascii_paths"] += int(not name.isascii())
            if ext == ".json":
                require(length <= MAX_BLOCK, "oversize document")
                raw = take(f, length)
                docs[name] = json.loads(raw)
                if name == SCENE:
                    scene_bytes = raw
            elif ext == ".tex":
                textures[name] = texture(f, length, unpack, stats)
            elif ext == ".mdl":
                stats["model_versions"][take(f, 8).decode()] += 1

        project = json.loads(path.with_name("project.json").read_bytes())
        require(project["file"] == SCENE and project["type"].lower() == "scene", "bad project")
        stats["project_type"]["type_" + ("lowercase" if project["type"] == "scene" else "mixed_case")] += 1
        props = project["general"]["properties"]
        for prop in props.values():
            stats["project_controls"][prop["type"]] += 1
        scene = docs[SCENE]
        stats["scene_versions"][str(scene["version"])] += 1
        stats["scene_keys"].update(scene.keys())
        projection = scene["general"]["orthogonalprojection"]
        layers = scene["objects"]
        check_visibility(scene_bytes, layers, stats)
        ids = {item["id"]: i for i, item in enumerate(layers)}
        require(len(ids) == len(layers), "duplicate id")
        direct = []
        test_item = None
        for i, obj in enumerate(layers):
            stats["fields"].update(obj.keys())
            if "parent" in obj:
                require(obj["parent"] in ids and ids[obj["parent"]] < i, "parent unresolved or follows child")
            for key in ("origin", "angles", "scale", "visible", "text", "alpha", "size", "color"):
                if key in obj:
                    val = obj[key]
                    form = "+".join(sorted(val)) if isinstance(val, dict) else type(val).__name__
                    stats[key][form] += 1
            for field, value in obj.items():
                if isinstance(value, dict) and "user" in value:
                    user = value["user"]
                    key = user["name"] if isinstance(user, dict) else user
                    stats["direct_user_refs"]["resolved" if key in props else "unresolved"] += 1
                    if key not in props:
                        stats["unresolved_user_fields"][field] += 1
            for effect in obj.get("effects", []):
                require(effect["file"] in docs, "missing effect")
                stats["links"]["effect"] += 1
            for snd in obj.get("sound", []):
                require(snd in entries, "missing sound")
                stats["links"]["sound"] += 1
            if obj.get("particle"):
                require(obj["particle"] in docs, "missing particle")
                stats["links"]["particle"] += 1
            ref = obj.get("image")
            if not ref:
                continue
            model = docs.get(ref)
            if model is None:
                stats["external_models"][ref] += 1
                continue
            if "puppet" in model:
                require(model["puppet"] in entries, "missing puppet")
                stats["links"]["puppet"] += 1
            mat = docs.get(model["material"])
            if mat is None:
                stats["external_materials"][model["material"]] += 1
                continue
            p, = mat["passes"]
            tex, = p["textures"]
            key = "materials/" + tex + ".tex"
            codec, is_sheet = textures[key]
            direct.append(codec)
            stats["direct_texture"][codec] += 1
            stats["direct_shader"][p["shader"]] += 1
            stats["direct_origin"][type(obj.get("origin")).__name__] += 1
            stats["direct_features"]["has_parent"] += int("parent" in obj)
            stats["direct_features"]["has_effect"] += int(bool(obj.get("effects")))
            stats["direct_features"]["is_sheet"] += int(is_sheet)
            if test_item is None and isinstance(obj.get("origin"), str):
                test_item = i
        for name, doc in docs.items():
            if "/" in name:
                stats["json_dirs"][name.split("/")[0]] += 1
            if name.startswith("effects/"):
                for p in doc["passes"]:
                    require(p["material"] in docs, "missing effect material")
                    stats["links"]["effect_material"] += 1
            elif name.startswith("particles/"):
                require(doc["material"] in docs, "missing particle material")
                stats["links"]["particle_material"] += 1
            elif name.startswith("materials/"):
                for p in doc["passes"]:
                    shader = "shaders/" + p["shader"]
                    local = all(shader + s in entries for s in (".vert", ".frag"))
                    stats["shader_pair"]["local" if local else "external_or_partial"] += 1
                    if not local:
                        stats["unresolved_shaders"][p["shader"]] += 1

        require(test_item is not None, "no literal image origin to test")
        roundtrip(f, version, base, entries)
        patch = move_one(scene_bytes, test_item)
        shifted = roundtrip(f, version, base, entries, patch)
        require(shifted > 0, "no offset shift exercised")
        return dict(workshop=path.parent.name, pkg=version, scene_version=scene["version"],
                    bytes=size, entries=len(entries), index_bytes=base,
                    resolution=[projection["width"], projection["height"]], objects=len(layers),
                    textures=len(textures), direct_layers=len(direct), video_layers=direct.count("MP4"),
                    unedited_identical=True, edited_origin_id=layers[test_item]["id"],
                    scene_size_delta=len(patch) - len(scene_bytes), shifted_entries=shifted,
                    untouched_entries_verified=len(entries) - 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("workshop", type=Path)
    parser.add_argument("--lz4", type=Path, default=Path("C:/msys64/ucrt64/bin/liblz4.dll"))
    parser.add_argument("--omit-workshop-ids", action="store_true",
                        help="Use positional sample numbers in the report instead of workshop IDs.")
    args = parser.parse_args()
    stats = defaultdict(Counter)
    unpack = lz4_reader(args.lz4)
    packages = []
    for path in sorted(args.workshop.rglob("scene.pkg")):
        try:
            packages.append(inspect(path, stats, unpack))
        except Exception as exc:
            raise RuntimeError(f"failed on {path.parent.name}") from exc
    require(packages, "no scene.pkg found")
    if args.omit_workshop_ids:
        for i, package in enumerate(packages, start=1):
            del package["workshop"]
            package["sample"] = f"S{i:02d}"
    stats["totals"].update(packages=len(packages), entries=sum(p["entries"] for p in packages),
                           video_only=sum(p["direct_layers"] == p["video_layers"] for p in packages),
                           objects=sum(p["objects"] for p in packages),
                           shifted_entries=sum(p["shifted_entries"] for p in packages))
    print(json.dumps(dict(stats=stats, packages=packages), indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
