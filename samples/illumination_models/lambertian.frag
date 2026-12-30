precision highp float;

/*
 * Lambertian illumination model
 * Formula: Ld = kd * Li (l * n)
 */

// Weights for diffuse component
uniform float Kd;

// Diffuse component
uniform vec3 diffuseColor; // 'Li' in the formula

varying vec3 lightDir;
varying vec3 vNormal;
varying vec3 vViewPosition;

void main() {
	vec3 n = normalize(vNormal);
	vec3 l = normalize(lightDir);
	
	float NdotL = max(dot(l, n), 0.0);
	
	gl_FragColor = vec4(Kd * diffuseColor * NdotL, 1.0);
}
