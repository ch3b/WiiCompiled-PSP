"""Split authored TEX0 mip levels at their GX tile boundaries."""

BLOCKS = {
    0: (8, 8, 32),  # I4
    1: (8, 4, 32),  # I8
    2: (8, 4, 32),  # IA4
    3: (4, 4, 32),  # IA8
    4: (4, 4, 32),  # RGB565
    5: (4, 4, 32),  # RGB5A3
    6: (4, 4, 64),  # RGBA8
    14: (8, 8, 32),  # CMPR
}


def texture_levels(texture):
    block_width, block_height, block_bytes = BLOCKS[texture.format]
    width, height = texture.width, texture.height
    offset = 0
    pixels = memoryview(texture.data)
    for _ in range(texture.num_images):
        across = (width + block_width - 1) // block_width
        down = (height + block_height - 1) // block_height
        size = across * down * block_bytes
        if offset + size > len(pixels):
            raise ValueError(f"Truncated GX mip chain in {texture.name}")
        yield width, height, pixels[offset:offset + size]
        offset += size
        width, height = max(1, width // 2), max(1, height // 2)
