// Model matrix
uniform mat4 modelMatrix;
uniform mat4 inverseModelMatrix;

// View matrix
uniform mat4 viewMatrix;

// Projection matrix
uniform mat4 projectionMatrix;

attribute vec3 position;
attribute vec3 normal;
varying vec3 wNormal;
varying vec3 wPosition;

void main() {
	// Calculating vertex position in world coordinates
	wPosition = (modelMatrix * vec4(position, 1.0)).xyz;
	
	// Calculate normals in world coordinates
	wNormal = (vec4(normal, 0.0) * inverseModelMatrix).xyz;
	
	// Calculating final position in clip space
	gl_Position = projectionMatrix * viewMatrix * vec4(wPosition, 1.0);
}
