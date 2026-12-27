//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#version 450

// A frame of a video over its target, upright and in red, green and blue (`VideoFrameDraw`).
layout(push_constant) uniform Draw {
    vec4 colorRows[3];
    vec2 origin;
    vec2 across;
    vec2 down;
    vec2 extent;
    float colorOffset;
    float textures;
    vec2 samples;
    vec2 colorScale;
    float transfer;
    float peak;
};
layout(set = 0, binding = 0) uniform sampler2D first;
layout(set = 0, binding = 1) uniform sampler2D second;
layout(set = 0, binding = 2) uniform sampler2D third;
layout(location = 0) out vec4 outColor;

// What is past the part that is seen is not a picture, and filtering would bring it in.
vec2 inside(vec2 place, vec2 end, vec2 size) {
    return min(place, end - 0.5 / size);
}

vec3 stored(vec2 place) {
    if (textures < 1.5) {
        return texture(first, place).rgb;
    }
    float luma = texture(first, inside(place, extent, vec2(textureSize(first, 0)))).r;
    vec2 color = place * colorScale + vec2(colorOffset, 0.0);
    color = inside(color, extent * colorScale, vec2(textureSize(second, 0)));
    return textures < 2.5 ? vec3(luma, texture(second, color).rg)
                          : vec3(luma, texture(second, color).r, texture(third, color).r);
}

// SMPTE ST 2084, between its values and light, of which 1 is 10000 candelas per square meter.
vec3 pqLight(vec3 value) {
    vec3 power = pow(clamp(value, 0.0, 1.0), vec3(1.0 / 78.84375));
    return pow(max(power - 0.8359375, 0.0) / (18.8515625 - 18.6875 * power), vec3(1.0 / 0.1593017578125));
}

float pqValue(float light) {
    float power = pow(clamp(light, 0.0, 1.0), 0.1593017578125);
    return pow((0.8359375 + 18.8515625 * power) / (1.0 + 18.6875 * power), 78.84375);
}

// Hybrid Log-Gamma of BT.2100, on its reference display of 1000 candelas.
vec3 hlgLight(vec3 value) {
    vec3 clamped = clamp(value, 0.0, 1.0);
    vec3 scene = mix(
        clamped * clamped / 3.0, (exp((clamped - 0.55991073) / 0.17883277) + 0.28466892) / 12.0,
        greaterThan(clamped, vec3(0.5))
    );
    return 0.1 * pow(max(dot(scene, vec3(0.2627, 0.6780, 0.0593)), 1e-6), 0.2) * scene;
}

// What a display of standard range, whose white is of 203 candelas, shows of a picture of high range: the
// curve of BT.2390 keeps what it can show and folds what is brighter.
vec3 standardRange(vec3 value) {
    vec3 light = transfer < 1.5 ? pqLight(value) : hlgLight(value);
    float brightest = max(max(light.r, light.g), max(light.b, 1e-6));
    float top = pqValue(peak / 10000.0);
    float white = pqValue(0.0203) / top;
    float knee = 1.5 * white - 0.5;
    float from = min(pqValue(brightest) / top, 1.0);
    float to = from;
    if (from > knee) {
        float t = (from - knee) / (1.0 - knee);
        float t2 = t * t;
        float t3 = t2 * t;
        to = (2.0 * t3 - 3.0 * t2 + 1.0) * knee + (t3 - 2.0 * t2 + t) * (1.0 - knee) + (3.0 * t2 - 2.0 * t3) * white;
    }
    light *= pqLight(vec3(to * top)).r / brightest / 0.0203;
    // From the colors of BT.2020 to those of BT.709.
    light = vec3(
        dot(light, vec3(1.6605, -0.5876, -0.0728)), dot(light, vec3(-0.1246, 1.1329, -0.0083)),
        dot(light, vec3(-0.0182, -0.1006, 1.1187))
    );
    return pow(clamp(light, 0.0, 1.0), vec3(1.0 / 2.2));
}

void main() {
    vec3 sum = vec3(0.0);
    vec2 corner = floor(gl_FragCoord.xy);
    for (float row = 0.5; row < samples.y; row += 1.0) {
        for (float column = 0.5; column < samples.x; column += 1.0) {
            vec2 texel = corner + vec2(column, row) / samples;
            sum += stored(origin + across * texel.x + down * texel.y);
        }
    }
    vec4 value = vec4(sum / (samples.x * samples.y), 1.0);
    vec3 color = vec3(dot(colorRows[0], value), dot(colorRows[1], value), dot(colorRows[2], value));
    outColor = vec4(transfer < 0.5 ? color : standardRange(color), 1.0);
}
