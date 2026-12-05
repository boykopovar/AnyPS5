#version 450
layout(push_constant) uniform Input { uint words[32]; } inputData;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0, std430) readonly buffer Data0 { uint words[]; } data0;
layout(set = 0, binding = 1, std430) readonly buffer Data1 { uint words[]; } data1;
layout(set = 0, binding = 2, std430) readonly buffer Data2 { uint words[]; } data2;
layout(set = 0, binding = 3, std430) readonly buffer Data3 { uint words[]; } data3;
layout(set = 0, binding = 4, std430) readonly buffer Data4 { uint words[]; } data4;
layout(set = 0, binding = 5, std430) readonly buffer Data5 { uint words[]; } data5;
layout(set = 0, binding = 6, std430) readonly buffer Data6 { uint words[]; } data6;
layout(set = 0, binding = 7, std430) readonly buffer Data7 { uint words[]; } data7;
layout(set = 0, binding = 8, std430) readonly buffer Data8 { uint words[]; } data8;
layout(set = 0, binding = 9, std430) readonly buffer Data9 { uint words[]; } data9;
layout(set = 0, binding = 10, std430) readonly buffer Data10 { uint words[]; } data10;
layout(set = 0, binding = 11, std430) readonly buffer Data11 { uint words[]; } data11;
layout(set = 0, binding = 12, std430) readonly buffer Guest { uint words[]; } guest[4];
void main() {
    uint sum = data0.words[0] + data1.words[0] + data2.words[0] + data3.words[0] + data4.words[0] + data5.words[0] + data6.words[0] + data7.words[0] + data8.words[0] + data9.words[0] + data10.words[0] + data11.words[0];
    sum += guest[0].words[0] + guest[1].words[0] + guest[2].words[0] + guest[3].words[0];
    color = vec4(sum == inputData.words[0] ? uintBitsToFloat(inputData.words[1]) : 0.0);
}
