#version 460
#extension GL_EXT_ray_query : require

// Lights the terrain with an ambient and a directional light, like the fixed-
// function lighting does, but determines whether the directional light is
// occluded by tracing a ray through the scene's acceleration structure.

uniform accelerationStructureEXT u_rtScene;
uniform sampler2D p3d_Texture0;
uniform vec4 p3d_ColorScale;

uniform vec3 sunDirection;
uniform vec3 sunColor;
uniform vec3 ambientColor;

in vec3 worldPos;
in vec3 worldNormal;
in vec2 texcoord;
in vec4 color;

out vec4 p3d_FragColor;

void main() {
  vec3 normal = normalize(worldNormal);
  float diffuse = max(dot(normal, sunDirection), 0.0);

  if (diffuse > 0.0) {
    // Offset the origin a little to avoid hitting the surface itself.
    rayQueryEXT query;
    rayQueryInitializeEXT(query, u_rtScene, gl_RayFlagsTerminateOnFirstHitEXT,
                          0xff, worldPos + normal * 0.05, 0.0, sunDirection, 1000.0);
    while (rayQueryProceedEXT(query)) {
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
      diffuse = 0.0;
    }
  }

  vec4 base = texture(p3d_Texture0, texcoord) * color * p3d_ColorScale;
  p3d_FragColor = vec4(base.rgb * (ambientColor + sunColor * diffuse), base.a);
}
