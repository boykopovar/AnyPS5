#version 450

layout(push_constant) uniform Parameters {
    vec4 palette[7];
    vec2 extent;
    uint linearOutput;
    float pqWhite;
} parameters;
layout(location = 0) flat in uint paletteIndex;
layout(location = 0) out vec4 color;

void main() {
    if (paletteIndex >= 0x01000000u) {
        color = unpackUnorm4x8(paletteIndex);
        if (parameters.linearOutput != 0u || parameters.pqWhite > 0.0) {
            color.rgb = mix(pow((color.rgb + 0.055) / 1.055, vec3(2.4)), color.rgb / 12.92, lessThanEqual(color.rgb, vec3(0.04045)));
        }
        if (parameters.pqWhite > 0.0) {
            mat3 to2020 = mat3(0.6274, 0.0691, 0.0164, 0.3293, 0.9195, 0.0880, 0.0433, 0.0114, 0.8956);
            vec3 p = pow(to2020 * color.rgb * (parameters.pqWhite / 10000.0), vec3(2610.0 / 16384.0));
            color.rgb = pow((3424.0 / 4096.0 + 2413.0 / 128.0 * p) / (1.0 + 2392.0 / 128.0 * p), vec3(2523.0 / 32.0));
        }
        return;
    }
    color = paletteIndex == 1u ? parameters.palette[1] : paletteIndex == 2u ? parameters.palette[2] : paletteIndex == 3u ? parameters.palette[3] : paletteIndex == 4u ? parameters.palette[4] : paletteIndex == 5u ? parameters.palette[5] : paletteIndex == 6u ? parameters.palette[6] : parameters.palette[0];
}
