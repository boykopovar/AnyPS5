#version 450

void main() {
    const uvec2 coordinate = uvec2(gl_FragCoord.xy);
    const uint value = coordinate.y * 256u + coordinate.x;
    gl_FragDepth = float(value) * uintBitsToFloat(0x37800080u);
}
