#!/usr/bin/env python3
"""Repair tiled lighting and stage vertex projection for FGO Arcade 11.51."""

import argparse
from compression import zstd
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import struct


INPUT_SHA256 = "ce30960c5ffe9385294bb4d6612d9427114f3cfb3d0c005a6cf4a1fd14ab9183"
SHADER_SHA256 = {
    "bg_v.glsl": "00a6cb15093221206cc4aae3ad7fbbf85abd401243086932f92d000c6ad9cf67",
    "common.glsl": "9de05796615089c8934d6a1d6664b1d6ac76dceadd2f730175c172c91baa267b",
    "tiled_light_v.glsl": "c5eba0b389d7e41d7c8791be7105ef8ebaa1cdf7e8c60f42ab0b6161dd3dc05d",
}


@dataclass(frozen=True)
class Entry:
    metadata_offset: int
    data_offset: int
    packed_size: int
    size: int


def directory(archive):
    if archive[:4] != b"FARc" or archive[24:28] != (170).to_bytes(4, "big"):
        raise ValueError("Unexpected FARC header")
    cursor = 32
    entries = {}
    for _ in range(170):
        end = archive.index(0, cursor)
        name = archive[cursor:end].decode("ascii")
        cursor = end + 1
        offset, packed, size, flags = struct.unpack_from(">4I", archive, cursor)
        if flags != 0x30 or name in entries or offset + packed > len(archive):
            raise ValueError(f"Invalid archive member {name}")
        entries[name] = Entry(cursor, offset, packed, size)
        cursor += 16
    if cursor != 8 + int.from_bytes(archive[4:8], "big"):
        raise ValueError("Invalid FARC directory length")
    return entries


def unpack(archive, entry):
    payload = archive[entry.data_offset:entry.data_offset + entry.packed_size]
    block_size, = struct.unpack_from("<I", payload)
    if block_size != 3072:
        raise ValueError("Unexpected FARC block size")
    count = (entry.size + block_size - 1) // block_size
    sizes = struct.unpack_from(f"<{count}I", payload, 4)
    cursor = 4 + 4 * count
    data = bytearray()
    for size in sizes:
        block = bytes(payload[cursor:cursor + size])
        cursor += size
        if block.startswith(b"\x28\xb5\x2f\xfd"):
            block = zstd.decompress(block)
        if len(block) != min(block_size, entry.size - len(data)):
            raise ValueError("Invalid block length")
        data.extend(block)
    if len(data) != entry.size or cursor > len(payload) or any(payload[cursor:]):
        raise ValueError("Invalid packed shader")
    return bytes(data)


def pack(data):
    block_size = 3072
    chunks = []
    for offset in range(0, len(data), block_size):
        block = data[offset:offset + block_size]
        compressed = zstd.compress(block, level=9)
        chunks.append(compressed if len(compressed) < len(block) else block)
    return struct.pack(f"<{len(chunks) + 1}I", block_size, *map(len, chunks)) + b"".join(chunks)


def replace_once(data, before, after):
    before, after = before.encode("ascii"), after.encode("ascii")
    if data.count(before) != 1:
        raise ValueError("Expected exactly one matching shader fragment")
    return data.replace(before, after, 1)


def patch_consumer(data):
    first = """void fetch_tile(out Tile out_tile){
	int tile_idx = calculate_tile_index();
	ivec2 tile = texelFetch(g_tiles, tile_idx).xy;
	out_tile.m_count = tile.x;
	out_tile.m_index_offset = tile.y;
}"""
    # This helper is shared by fragment and compute stages. MAX_LIGHT_COUNT_IN_TILE
    # is only supplied to the producer. Both captured 11.51 producers declare 48.
    helper = """void fetch_bounded_tile(out Tile out_tile, int tile_idx){
	const int lights_per_tile = 48;
	out_tile.m_count = 0;
	out_tile.m_index_offset = 0;
	if(tile_idx < 0 || tile_idx >= TILE_COUNT_H * TILE_COUNT_V * TILE_COUNT_D){
		return;
	}
	ivec2 tile = texelFetch(g_tiles, tile_idx).xy;
	int expected_offset = tile_idx * lights_per_tile;
	if(tile.x > 0 && tile.x <= lights_per_tile && tile.y == expected_offset){
		out_tile.m_count = tile.x;
		out_tile.m_index_offset = expected_offset;
	}
}
"""
    data = replace_once(data, first, """void fetch_tile(out Tile out_tile){
	fetch_bounded_tile(out_tile, calculate_tile_index());
}""")
    data = replace_once(data, "#if COMPUTE_SHADER\n#else//COMPUTE_SHADER\nint calculate_tile_index(){",
                        helper + "#if COMPUTE_SHADER\n#else//COMPUTE_SHADER\nint calculate_tile_index(){")
    second = """void fetch_tile(out Tile out_tile, const vec4 projection){
	int tile_idx = calculate_tile_index(projection);
	if(tile_idx < 0){
		out_tile.m_count = 0;
		out_tile.m_index_offset = 0;
	}else{
		ivec2 tile = texelFetch(g_tiles, tile_idx).xy;
		out_tile.m_count = tile.x;
		out_tile.m_index_offset = tile.y;
	}
}"""
    return replace_once(data, second, """void fetch_tile(out Tile out_tile, const vec4 projection){
	fetch_bounded_tile(out_tile, calculate_tile_index(projection));
}""")


def patch_producer(data):
    # Initialize both words before frustum culling can return. The capacity is
    # measured in output tiles and index slots, not in total scene lights.
    data = replace_once(data, "\tconst uint tile_idx = gl_VertexID;", """	const uint tile_idx = gl_VertexID;
	if(tile_idx >= uint(TILE_X_COUNT * TILE_Y_COUNT * TILE_Z_COUNT) ||
			tile_idx >= uint(g_tile.m_tiles.length())){
		return;
	}
	int idx = int(tile_idx) * MAX_LIGHT_COUNT_IN_TILE;
	g_tile.m_tiles[tile_idx].m_index_offset = idx;
	if(idx + MAX_LIGHT_COUNT_IN_TILE > g_light_indices.m_light_indices.length()){
		g_tile.m_tiles[tile_idx].m_count = 0;
		return;
	}""")
    return replace_once(data, """	int light_count = int(g_light_count);
	int idx = int(tile_idx) * MAX_LIGHT_COUNT_IN_TILE;
	g_tile.m_tiles[tile_idx].m_index_offset = idx;""", "\tint light_count = int(g_light_count);")


def patch_projection(data):
    # The game supplies four combined model-view-projection rows for static
    # stage geometry. Wind moves vertices in world space and still needs the
    # separate projection used by the stock shader.
    world_space = "".join(
        f"\tgl_Position.{axis} = dot(g_projection_view[{row}], p);\n"
        for row, axis in enumerate("xyzw")
    )
    local_space = "".join(
        f"\tgl_Position.{axis} = dot(PROJ_VIEW_WORLD_ROW({row}), a_position);\n"
        for row, axis in enumerate("xyzw")
    )
    if local_space.encode("ascii") not in data:
        raise ValueError("Expected the stock combined-transform projection")
    branch = "#elif HAVE_VERTEX_COLOR\n"
    return replace_once(data, branch + world_space,
                        branch + "\tif (wind) {\n" + world_space +
                        "\t} else {\n" + local_space + "\t}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.input.resolve() == args.output.resolve() or args.output.exists():
        parser.error("Output must be a new file")
    original = args.input.read_bytes()
    if sha256(original).hexdigest() != INPUT_SHA256:
        parser.error("Input SHA-256 differs from the verified 11.51 shader archive")
    entries = directory(original)
    result = bytearray(original)
    updates = {}
    for name, patch in (
        ("common.glsl", patch_consumer),
        ("tiled_light_v.glsl", patch_producer),
        ("bg_v.glsl", patch_projection),
    ):
        source = unpack(original, entries[name])
        if sha256(source).hexdigest() != SHADER_SHA256[name]:
            raise ValueError(f"Unexpected shader source for {name}")
        updates[name] = patch(source)
        packed = pack(updates[name])
        result.extend(bytes(-len(result) % 16))
        struct.pack_into(">3I", result, entries[name].metadata_offset,
                         len(result), len(packed), len(updates[name]))
        result.extend(packed)
    staged_entries = directory(result)
    if staged_entries.keys() != entries.keys():
        raise ValueError("Archive members changed")
    for name, entry in entries.items():
        expected = updates[name] if name in updates else unpack(original, entry)
        if unpack(result, staged_entries[name]) != expected:
            raise ValueError(f"Round-trip mismatch for {name}")
        if name not in updates and staged_entries[name] != entry:
            raise ValueError(f"Unrelated directory entry changed for {name}")
    with args.output.open("xb") as output:
        output.write(result)
    print(f"Verified all {len(entries)} members, {len(entries) - len(updates)} unchanged.")
    print(f"{sha256(result).hexdigest()}  {args.output}")


if __name__ == "__main__":
    main()
