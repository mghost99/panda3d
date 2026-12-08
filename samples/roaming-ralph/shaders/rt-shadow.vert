#version 460

// Passes the world-space position and normal on to the fragment shader, which
// traces a ray toward the sun to determine whether the point is in shadow.

uniform mat4 p3d_ModelViewProjectionMatrix;
uniform mat4 p3d_ModelMatrix;

in vec4 p3d_Vertex;
in vec3 p3d_Normal;
in vec2 p3d_MultiTexCoord0;
in vec4 p3d_Color;

out vec3 worldPos;
out vec3 worldNormal;
out vec2 texcoord;
out vec4 color;

void main() {
  gl_Position = p3d_ModelViewProjectionMatrix * p3d_Vertex;
  worldPos = (p3d_ModelMatrix * p3d_Vertex).xyz;
  worldNormal = normalize(mat3(p3d_ModelMatrix) * p3d_Normal);
  texcoord = p3d_MultiTexCoord0;
  color = p3d_Color;
}
