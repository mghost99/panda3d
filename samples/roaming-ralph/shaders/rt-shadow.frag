#version 460
#extension GL_EXT_ray_query : require

// Darkens the parts of the terrain that the sun does not reach.  Points that
// face away from the sun are in shadow, and for the others, a ray is traced
// toward the sun through the scene's acceleration structure to find out
// whether something is in the way.  The sunlit parts keep the same color as
// they have without ray tracing.

uniform accelerationStructureEXT u_rtScene;
uniform sampler2D p3d_Texture0;
uniform vec4 p3d_ColorScale;

uniform vec3 sunDirection;
uniform vec3 shadowColor;

in vec3 worldPos;
in vec3 worldNormal;
in vec2 texcoord;
in vec4 color;

out vec4 p3d_FragColor;

void main() {
  vec3 normal = normalize(worldNormal);

  // Fade into the shadow over a small angle, so that the shadow terminator on
  // curved surfaces is not a hard edge.
  float light = smoothstep(0.0, 0.15, dot(normal, sunDirection));

  if (light > 0.0) {
    // Offset the origin a little to avoid hitting the surface itself.
    rayQueryEXT query;
    rayQueryInitializeEXT(query, u_rtScene, gl_RayFlagsTerminateOnFirstHitEXT,
                          0xff, worldPos + normal * 0.05, 0.0, sunDirection, 1000.0);
    while (rayQueryProceedEXT(query)) {
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
      light = 0.0;
    }
  }

  vec4 base = texture(p3d_Texture0, texcoord) * color * p3d_ColorScale;
  p3d_FragColor = vec4(base.rgb * mix(shadowColor, vec3(1.0), light), base.a);
}
