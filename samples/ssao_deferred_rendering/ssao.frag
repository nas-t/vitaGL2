precision highp float;

uniform highp sampler2D gDepthMap;
uniform sampler2D gNormal;
uniform sampler2D noiseTexture; 

uniform vec3 kernel[64];

// Tile noise texture over screen based on screen dimensions divided by noise size
const vec2 noiseScale = vec2(960.0 / 4.0, 544.0 / 4.0);

uniform mat4 projectionMatrix;
uniform mat4 invProjectionMatrix;

vec3 CalcViewPos(vec2 texcoords)
{
	vec4 clip_space_pos = vec4(texcoords, texture2D(gDepthMap, texcoords).x, 1.0);
	clip_space_pos = clip_space_pos * 2.0 - vec4(1.0, 1.0, 1.0, 1.0);
	vec4 view_pos = invProjectionMatrix * clip_space_pos;
	return view_pos.xyz / view_pos.w;
}

varying vec2 vTexcoords;

void main() {
	// get input for SSAO algorithm
	vec3 fragPos = CalcViewPos(vTexcoords);
	vec3 normal = normalize(texture2D(gNormal, vTexcoords).xyz);
	vec3 randomVec = normalize(texture2D(noiseTexture, vTexcoords * noiseScale).xyz);
	
	// Create TBN change-of-basis matrix: from tangent-space to view-space
	vec3 tangent = normalize(randomVec - normal * dot(randomVec, normal));
	vec3 bitangent = cross(normal, tangent);
	mat3 TBN = mat3(tangent, bitangent, normal);
	
	// Iterate over the sample kernel and calculate occlusion factor
	float occlusion = 0.0;
	for (int i = 0; i < 64; ++i) {
		// Get sample position
		vec3 samplePos = TBN * kernel[i]; // Get the sample to camera space
		samplePos = fragPos + samplePos * 0.5; 
		
		// Project sample position (to sample texture) (to get position on screen/texture)
		vec4 offset = vec4(samplePos, 1.0);
		offset = projectionMatrix * offset; // Get the offset to clip space
		offset.xyz /= offset.w; // Normalize the value
		offset.xyz = offset.xyz * 0.5 + 0.5; // Get it in [0, 1] range
		
		// Get sample depth
		float sampleDepth = CalcViewPos(offset.xy).z;
		
		// Range check & accumulate
		float rangeCheck = smoothstep(0.0, 1.0, 0.5 / abs(fragPos.z - sampleDepth));
		occlusion += (sampleDepth >= samplePos.z + 0.025 ? 1.0 : 0.0) * rangeCheck;		   
	}
	occlusion = 1.0 - (occlusion / 64.0);
	
	gl_FragColor = vec4(vec3(occlusion), 1.0);
}
