precision highp float;

uniform highp sampler2D gDepthMap;
uniform sampler2D gNormal;
uniform sampler2D SSAO;

uniform mat4 invProjectionMatrix;

uniform vec3 lightPosition;
uniform vec3 lightColor;
uniform float linearAttenuation;
uniform float quadraticAttenuation;

vec3 CalcViewPos(vec2 texcoords)
{
	vec4 clip_space_pos = vec4(texcoords, texture2D(gDepthMap, texcoords).x, 1.0);
	clip_space_pos = clip_space_pos * 2.0 - vec4(1.0, 1.0, 1.0, 1.0);
	vec4 view_pos = invProjectionMatrix * clip_space_pos;
	return view_pos.xyz / view_pos.w;
}

varying vec2 vTexcoords;

void main() {
	// Reconstruct view position from depth buffer
	vec3 FragPos = CalcViewPos(vTexcoords);
	
	// retrieve data from gbuffer
	vec3 Normal = texture2D(gNormal, vTexcoords).xyz;
	vec3 Diffuse = vec3(0.95, 0.95, 0.95);
	float AmbientOcclusion = texture2D(SSAO, vTexcoords).x;
	
	// Ambient coefficient
	vec3 ambient = 0.3 * Diffuse * AmbientOcclusion;
	vec3 lighting  = ambient; 
	vec3 viewDir  = normalize(-FragPos);
	
	// Diffuse coefficient
	vec3 lightDir = normalize(lightPosition - FragPos);
	vec3 diffuse = max(dot(Normal, lightDir), 0.0) * Diffuse * lightColor;
	
	// Specular coefficient
	vec3 halfwayDir = normalize(lightDir + viewDir);  
	float spec = pow(max(dot(Normal, halfwayDir), 0.0), 8.0);
	vec3 specular = lightColor * spec;
	
	// Attenuation (Linear and Quadratic)
	float dist = length(lightPosition - FragPos);
	float attenuation = 1.0 / (1.0 + linearAttenuation * dist + quadraticAttenuation * dist * dist);
	diffuse *= attenuation;
	specular *= attenuation;
	lighting += diffuse + specular;

	gl_FragColor = vec4(lighting, 1.0);
}
