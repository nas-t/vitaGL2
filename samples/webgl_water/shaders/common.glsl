// From WebGL Water, http://madebyevan.com/webgl-water/
// Copyright 2011 Evan Wallace, released under the MIT license
const float IOR_AIR = 1.0;
const float IOR_WATER = 1.333;
const vec3 abovewaterColor = vec3(0.25, 1.0, 1.25);
const vec3 underwaterColor = vec3(0.4, 0.9, 1.0);
const float poolHeight = 1.0;
uniform vec3 light;
uniform vec3 sphereCenter;
uniform float sphereRadius;
uniform sampler2D tiles;
uniform sampler2D causticTex;
uniform sampler2D water;

vec2 intersectCube(vec3 origin, vec3 ray, vec3 cubeMin, vec3 cubeMax) {
  vec3 tMin = (cubeMin - origin) / ray;
  vec3 tMax = (cubeMax - origin) / ray;
  vec3 t1 = min(tMin, tMax);
  vec3 t2 = max(tMin, tMax);
  float tNear = max(max(t1.x, t1.y), t1.z);
  float tFar = min(min(t2.x, t2.y), t2.z);
  return vec2(tNear, tFar);
}

float intersectSphere(vec3 origin, vec3 ray, vec3 sphereCenter, float sphereRadius) {
  vec3 toSphere = origin - sphereCenter;
  float a = dot(ray, ray);
  float b = 2.0 * dot(toSphere, ray);
  float c = dot(toSphere, toSphere) - sphereRadius * sphereRadius;
  float discriminant = b*b - 4.0*a*c;
  float t = (-b - sqrt(max(discriminant, 0.0))) / (2.0 * a);
  bool hit = discriminant > 0.0 && t > 0.0;
  return hit ? t : 1.0e6;
}

float cubed(float x) {
  return x * x * x;
}

/* The colour of the ball or of the pool at a point. The original has a function for each and reads the textures behind
   conditions. Here every pixel reads all three once, and choices are made between finished values: where neighbouring
   pixels take different ways through a shader, the GPU of the Vita can hang. The tiles also keep their mipmaps.
   A caller that knows on which side of the surface the point is says so: then the compiler leaves out half of it. */
const int ANYWHERE = 0;
const int ABOVE = 1;
const int BELOW = 2;
vec3 getColor(vec3 point, bool onSphere, int side, out float waterLevel) {
  vec3 refractedLight = refract(-light, vec3(0.0, 1.0, 0.0), IOR_AIR / IOR_WATER);
  waterLevel = 0.0;
  if (side == ANYWHERE) waterLevel = texture2D(water, point.xz * 0.5 + 0.5).r;
  vec4 caustic = vec4(0.0);
  if (side != ABOVE) caustic = texture2D(causticTex, 0.75 * (point.xz - point.y * refractedLight.xz / refractedLight.y) * 0.5 + 0.5);
  bool underWater = side == BELOW || side == ANYWHERE && point.y < waterLevel;

  bool wallX = abs(point.x) > 0.999;
  bool wallZ = abs(point.z) > 0.999;
  vec2 tileX = point.yz * 0.5 + vec2(1.0, 0.5);
  vec2 tileZ = point.yx * 0.5 + vec2(1.0, 0.5);
  vec2 tile = point.xz * 0.5 + 0.5;
  tile = wallZ ? tileZ : tile;
  tile = wallX ? tileX : tile;
  vec3 wallColor = texture2D(tiles, tile).rgb;
  float lightX = refractedLight.x * point.x;
  float lightZ = refractedLight.z * point.z;
  float wallLight = -refractedLight.y;
  wallLight = wallZ ? lightZ : wallLight;
  wallLight = wallX ? lightX : wallLight;
  wallLight = max(0.0, wallLight);

  /* ball: ambient occlusion with walls */
  float gray = 0.5;
  gray *= 1.0 - 0.9 * cubed(sphereRadius / (1.0 + sphereRadius - abs(point.x)));
  gray *= 1.0 - 0.9 * cubed(sphereRadius / (1.0 + sphereRadius - abs(point.z)));
  gray *= 1.0 - 0.9 * cubed(sphereRadius / (point.y + 1.0 + sphereRadius));
  /* ball: caustics */
  vec3 toPoint = (point - sphereCenter) / sphereRadius;
  float ballLight = max(0.0, dot(-refractedLight, toPoint)) * 0.5;
  float ballCaustic = ballLight * caustic.r * 4.0;
  ballLight = underWater ? ballCaustic : ballLight;
  vec3 ballColor = vec3(gray + ballLight);

  /* pool: ambient occlusion of the pool and of the ball */
  float scale = 0.5 / length(point);
  float near = 1.0 / dot(toPoint, toPoint);
  scale *= 1.0 - 0.9 * near * near;
  /* pool: caustics under water, above it the shadow of the rim */
  float wallCaustic = caustic.r * 2.0 * caustic.g;
  vec2 t = intersectCube(point, -refractedLight, vec3(-1.0, -poolHeight, -1.0), vec3(1.0, 2.0, 1.0));
  float rim = 0.5 / (1.0 + exp(-200.0 / (1.0 + 10.0 * (t.y - t.x)) * (point.y - refractedLight.y * t.y - 2.0 / 12.0)));
  float lit = underWater ? wallCaustic : rim;
  wallColor *= scale + wallLight * lit;

  return onSphere ? ballColor : wallColor;
}
