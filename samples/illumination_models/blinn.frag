precision highp float;

/*
 * Blinn-Phong illumination model
 * Formula: Lf = Le + kaLa + Li(kdLd(l * n) + ksLs(n * h) ^ a)
 */

// Weights for ambient, diffuse and specular components
uniform float Ka;
uniform float Kd;
uniform float Ks;

// Shininess coefficient
uniform float shininess;

// Ambient, diffuse and specular components
uniform vec3 ambientColor; // 'La' in the formula
uniform vec3 diffuseColor; // 'Ld' in the formula
uniform vec3 specularColor; // 'Ls' in the formula

varying vec3 lightDir;
varying vec3 vNormal;
varying vec3 vViewPosition;

void main() {
	// Weighting ambient component
	vec3 color = Ka * ambientColor;
	
	vec3 n = normalize(vNormal);
	vec3 l = normalize(lightDir);
	float NdotL = max(dot(l, n), 0.0);
	
	// Calculating specular component if the angle between light vector and fragment normal is positive
	if (NdotL > 0.0) {
		vec3 v = normalize(vViewPosition);
		
		// Calculating half vector
		vec3 h = normalize(l + v);
		
		// Calculating specular component
		float NdotH = max(dot(h, n), 0.0);
		float specular = pow(NdotH, shininess); // (n * h) ^ a
		
		// Adding diffuse and specular component contribution to the final fragment color
		color += Kd * diffuseColor * NdotL + Ks * specularColor * specular;
	}
	
	gl_FragColor = vec4(color, 1.0);
}
