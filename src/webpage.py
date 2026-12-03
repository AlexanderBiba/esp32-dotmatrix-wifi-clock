import gzip

def html_to_cpp_header(html_file, header_file):
    with open(html_file, 'rb') as file:
        html_bytes = file.read()

    gz_bytes = gzip.compress(html_bytes, compresslevel=9)
    hex_lines = []
    for i in range(0, len(gz_bytes), 16):
        chunk = gz_bytes[i:i + 16]
        hex_lines.append("  " + ", ".join(f"0x{b:02X}" for b in chunk))

    array_body = ",\n".join(hex_lines)
    cpp_content = (
        "#ifndef APP_WEB_PAGE_H\n"
        "#define APP_WEB_PAGE_H\n"
        "#include <Arduino.h>\n"
        f"// Original HTML: {len(html_bytes)} bytes, Gzipped: {len(gz_bytes)} bytes\n"
        f"const size_t WebPageGzLen = {len(gz_bytes)};\n"
        "const uint8_t WebPageGz[] PROGMEM = {\n"
        f"{array_body}\n"
        "};\n"
        "#endif\n"
    )

    with open(header_file, 'w') as file:
        file.write(cpp_content)

    print(f"Converted {html_file} ({len(html_bytes)} B) -> {header_file} ({len(gz_bytes)} B gzipped).")

if __name__ == "__main__":
    html_to_cpp_header('src/webpage.html', 'src/webpage.h')
