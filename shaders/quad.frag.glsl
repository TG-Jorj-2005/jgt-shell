#version 300 es
precision highp float;

in vec2 vPixel;
in vec2 vLocal;
in vec2 vUv;
in vec4 vColor;
out vec4 outputColor;

uniform int mode;
uniform sampler2D atlas;
uniform vec2 rectSize;
uniform vec4 radii;
uniform float borderWidth;
uniform vec4 borderColor;
uniform int stopCount;
uniform vec4 gradientLine;
uniform vec4 stopOffsets;
uniform vec4 stopColors[4];
uniform bool hasClip;
uniform vec3 clipX;
uniform vec3 clipY;
uniform vec2 clipSize;
uniform float clipRadius;

float cornerDistance(vec2 position, float radius, float distanceToEdge) {
    if (radius > 0.0 && position.x < radius && position.y < radius) {
        return max(distanceToEdge, length(position - vec2(radius)) - radius);
    }
    return distanceToEdge;
}

float roundedDistance(vec2 p, vec2 size, vec4 r) {
    vec2 d = abs(p - size * 0.5) - size * 0.5;
    float distanceToEdge = length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
    distanceToEdge = cornerDistance(p, r.x, distanceToEdge);
    distanceToEdge = cornerDistance(vec2(size.x - p.x, p.y), r.y, distanceToEdge);
    distanceToEdge = cornerDistance(size - p, r.z, distanceToEdge);
    return cornerDistance(vec2(p.x, size.y - p.y), r.w, distanceToEdge);
}

float coverage(float d) {
    return clamp(0.5 - d / max(fwidth(d), 0.0001), 0.0, 1.0);
}

vec4 gradientColor() {
    vec2 line = gradientLine.zw - gradientLine.xy;
    float extent = max(abs(line.x), abs(line.y));
    float position = 0.0;
    if (extent > 0.0) {
        vec2 direction = line / extent;
        position = clamp(dot((vLocal - gradientLine.xy) / extent, direction)
                         / dot(direction, direction), 0.0, 1.0);
    }
    vec4 result = stopColors[0];
    for (int i = 1; i < stopCount; ++i) {
        if (position < stopOffsets[i]) {
            float width = stopOffsets[i] - stopOffsets[i - 1];
            if (width > 0.0) {
                result = mix(result, stopColors[i],
                             clamp((position - stopOffsets[i - 1]) / width, 0.0, 1.0));
            }
            break;
        }
        result = stopColors[i];
    }
    return result;
}

void main() {
    vec4 color = vColor;
    if (mode == 1) {
        if (stopCount > 0) {
            color = gradientColor();
        }
        if (borderWidth > 0.0) {
            vec2 innerSize = rectSize - 2.0 * borderWidth;
            float inner = 0.0;
            if (min(innerSize.x, innerSize.y) > 0.0) {
                inner = coverage(roundedDistance(vLocal - borderWidth, innerSize,
                                                 max(radii - borderWidth, 0.0)));
            }
            color = mix(borderColor, color, inner);
        }
        color *= coverage(roundedDistance(vLocal, rectSize, radii));
    } else if (mode == 2 || mode == 4) {
        color = texture(atlas, vUv) * vColor.a;
    } else if (mode == 3) {
        color *= texture(atlas, vUv).r;
    }
    if (hasClip) {
        vec3 position = vec3(vPixel, 1.0);
        vec2 p = vec2(dot(clipX, position), dot(clipY, position));
        color *= coverage(roundedDistance(p, clipSize, vec4(clipRadius)));
    }
    outputColor = color;
}
