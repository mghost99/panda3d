#version 460
#extension GL_EXT_ray_query : require

// Lights the terrain with the sun and the ambient light, leaving out the sun
// where it does not reach.  Points that face away from the sun are in shadow,
// and for the others, a ray is traced toward the sun through the scene's
// acceleration structure to find out whether something is in the way.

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

  // Points facing away from the sun get no sunlight, and fade into the
  // shadow gradually, as with the other lighting.
  float diffuse = max(dot(normal, sunDirection), 0.0);
  float visible = 1.0;

  if (diffuse > 0.0) {
    // Offset the origin a little to avoid hitting the surface itself.
    rayQueryEXT query;
    rayQueryInitializeEXT(query, u_rtScene, gl_RayFlagsTerminateOnFirstHitEXT,
                          0xff, worldPos + normal * 0.05, 0.0, sunDirection, 1000.0);
    while (rayQueryProceedEXT(query)) {
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
      visible = 0.0;
    }
  }

  vec4 base = texture(p3d_Texture0, texcoord) * color * p3d_ColorScale;
  p3d_FragColor = vec4(base.rgb * (ambientColor + sunColor * diffuse * visible), base.a);
}
