#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <print>
#include <numbers>
#include <typeinfo>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include <cstdlib>

#include <support/error.hpp>
#include <support/program.hpp>
#include <support/checkpoint.hpp>
#include <support/debug_output.hpp>

#include <vmlib/stdtypes.hpp>
#include <vmlib/transform3d.hpp>

#include "defaults.hpp"
#include "input.hpp"
#include "camera.hpp"
#include "runconfig.hpp"

#include <rapidobj/rapidobj.hpp>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include "stb_image.h"

namespace
{
	void glfw_callback_error_( int, char const* );

	void glfw_callback_key_( GLFWwindow*, int, int, int, int );
	void glfw_callback_motion_( GLFWwindow*, double, double );

	struct GLFWCleanupHelper {
		~GLFWCleanupHelper();
	};
	struct GLFWWindowDeleter {
		~GLFWWindowDeleter();
		GLFWwindow* window;
	};

	struct MeshPart {
		GLuint vao = 0;
		GLuint positionVBO = 0;
		GLuint normalVBO = 0;
		GLuint texcoordVBO = 0;
		GLuint diffuseTex = 0;
		GLsizei vertexCount = 0;

		Vec3f Ka{ 0.f, 0.f, 0.f };
		Vec3f Kd{ 1.f, 1.f, 1.f };
		Vec3f Ks{ 0.f, 0.f, 0.f };
		float Ns = 1.f;

		bool hasReflection = false;
	};

	struct ModelAsset {
		std::vector<MeshPart> parts;
	};

	inline GLuint load_diffuse_texture_srgb( std::string const& path ) {
		int w = 0, h = 0, channels = 0;
		stbi_uc* pixels = stbi_load( path.c_str(), &w, &h, &channels, 4 );
		if( !pixels ) {
			throw Error( "stbi_load failed for '{}': {}", path, stbi_failure_reason() );
		}

		GLuint tex = 0;
		glGenTextures( 1, &tex );
		glBindTexture( GL_TEXTURE_2D, tex );

		glTexImage2D( GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels );
		stbi_image_free( pixels );

		glGenerateMipmap( GL_TEXTURE_2D );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
		glTexParameterf( GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 6.f );

		glBindTexture( GL_TEXTURE_2D, 0 );
		return tex;
	}

	inline MeshPart build_mesh_part(
		std::vector<Vec3f> const& positions,
		std::vector<Vec3f> const& normals,
		std::vector<Vec2f> const& texcoords,
		int materialId,
		std::vector<rapidobj::Material> const& materials,
		std::string const& assetPrefix
	) {
		MeshPart part{};
		part.vertexCount = static_cast<GLsizei>( positions.size() );

		if( materialId >= 0 && static_cast<std::size_t>( materialId ) < materials.size() ) {
			auto const& mat = materials[static_cast<std::size_t>( materialId )];
			part.Ka = Vec3f{ mat.ambient[0], mat.ambient[1], mat.ambient[2] };
			part.Kd = Vec3f{ mat.diffuse[0], mat.diffuse[1], mat.diffuse[2] };
			part.Ks = Vec3f{ mat.specular[0], mat.specular[1], mat.specular[2] };
			part.Ns = mat.shininess;
			part.hasReflection = ( mat.illum == 8 );

			if( !mat.diffuse_texname.empty() )
			{
				part.diffuseTex = load_diffuse_texture_srgb( assetPrefix + mat.diffuse_texname );
			}

		}
		glGenBuffers( 1, &part.positionVBO );
		glBindBuffer( GL_ARRAY_BUFFER, part.positionVBO );
		glBufferData( GL_ARRAY_BUFFER, positions.size() * sizeof( Vec3f ), positions.data(), GL_STATIC_DRAW );

		glGenBuffers( 1, &part.normalVBO );
		glBindBuffer( GL_ARRAY_BUFFER, part.normalVBO );
		glBufferData( GL_ARRAY_BUFFER, normals.size() * sizeof( Vec3f ), normals.data(), GL_STATIC_DRAW );

		glGenBuffers( 1, &part.texcoordVBO );
		glBindBuffer( GL_ARRAY_BUFFER, part.texcoordVBO );
		glBufferData( GL_ARRAY_BUFFER, texcoords.size() * sizeof( Vec2f ), texcoords.data(), GL_STATIC_DRAW );

		glGenVertexArrays( 1, &part.vao );
		glBindVertexArray( part.vao );

		glBindBuffer( GL_ARRAY_BUFFER, part.positionVBO );
		glVertexAttribPointer( 0, 3, GL_FLOAT, GL_FALSE, 0, nullptr );
		glEnableVertexAttribArray( 0 );

		glBindBuffer( GL_ARRAY_BUFFER, part.normalVBO );
		glVertexAttribPointer( 1, 3, GL_FLOAT, GL_FALSE, 0, nullptr );
		glEnableVertexAttribArray( 1 );

		glBindBuffer( GL_ARRAY_BUFFER, part.texcoordVBO );
		glVertexAttribPointer( 2, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
		glEnableVertexAttribArray( 2 );

		glBindVertexArray( 0 );
		glBindBuffer( GL_ARRAY_BUFFER, 0 );

		return part;
	}

	inline ModelAsset load_model_asset(
		std::string const& objPath,
		std::string const& assetPrefix
	) {
		auto result = rapidobj::ParseFile( objPath );
		if( result.error ) {
			throw Error( "rapidobj::ParseFile failed for '{}': {}", objPath, result.error.code.message() );
		}
		if( !rapidobj::Triangulate( result ) ) {
			throw Error( "rapidobj::Triangulate failed for '{}'", objPath );
		}

		struct Bucket {
			std::vector<Vec3f> positions;
			std::vector<Vec3f> normals;
			std::vector<Vec2f> texcoords;
		};

		std::unordered_map<int, Bucket> buckets;

		for( auto const& shape : result.shapes ) {
			auto const& indices = shape.mesh.indices;
			auto const& matIds = shape.mesh.material_ids;

			for( std::size_t i = 0; i + 2 < indices.size(); i += 3 ) {
				std::size_t const triIdx = i / 3;
				int const matId = ( triIdx < matIds.size() ) ? matIds[triIdx] : -1;
				Bucket& b = buckets[matId];

				for( std::size_t k = 0; k < 3; ++k ) {
					auto const& idx = indices[i + k];

					b.positions.emplace_back( Vec3f{
						result.attributes.positions[static_cast<std::size_t>( idx.position_index ) * 3 + 0],
						result.attributes.positions[static_cast<std::size_t>( idx.position_index ) * 3 + 1],
						result.attributes.positions[static_cast<std::size_t>( idx.position_index ) * 3 + 2]
					} );

					if( idx.normal_index >= 0 ) {
						b.normals.emplace_back( Vec3f{
							result.attributes.normals[static_cast<std::size_t>( idx.normal_index ) * 3 + 0],
							result.attributes.normals[static_cast<std::size_t>( idx.normal_index ) * 3 + 1],
							result.attributes.normals[static_cast<std::size_t>( idx.normal_index ) * 3 + 2]
						} );
					}
					else {
						b.normals.emplace_back( Vec3f{ 0.f, 1.f, 0.f } );
					}

					if( idx.texcoord_index >= 0 ) {
						b.texcoords.emplace_back( Vec2f{
							result.attributes.texcoords[static_cast<std::size_t>( idx.texcoord_index ) * 2 + 0],
							result.attributes.texcoords[static_cast<std::size_t>( idx.texcoord_index ) * 2 + 1]
						} );
					}
					else {
						b.texcoords.emplace_back( Vec2f{ 0.f, 0.f } );
					}
				}
			}
		}

		ModelAsset asset;
		asset.parts.reserve( buckets.size() );

		for( auto& [matId, b] : buckets ) {
			if( !b.positions.empty() ) {
				asset.parts.push_back( build_mesh_part(
					b.positions,
					b.normals,
					b.texcoords,
					matId,
					result.materials,
					assetPrefix
				) );
			}
		}

		return asset;
	}

	inline void destroy_mesh_part( MeshPart& part ) {
		if( part.vao != 0 )
		{
			glDeleteVertexArrays( 1, &part.vao );
			part.vao = 0;
		}
		GLuint vbos[3] = { part.positionVBO, part.normalVBO, part.texcoordVBO };
		glDeleteBuffers( 3, vbos );
		part.positionVBO = part.normalVBO = part.texcoordVBO = 0;

		glDeleteTextures( 1, &part.diffuseTex );

		part.diffuseTex = 0;
		part.vertexCount = 0;
	}

	inline void destroy_model_asset( ModelAsset& asset ) {
		for( auto& part : asset.parts )
		{
			destroy_mesh_part( part );
		}
		asset.parts.clear();
	}

	inline float datime(
		float& phase,
		float dt,
		bool enable,
		bool pause
	) {
		if (!enable) {
			return 0.0f;
		}
		if (!pause) {
			constexpr float kCycleDuration = 30.0f;
			phase += dt / kCycleDuration;
			phase -= std::floor(phase);
		}

		float const hour = phase * 24.0f;

		if (hour >= 10.f && hour <= 16.0f) {
			return 0.0f;
		}

		if (hour > 16.f && hour < 22.0f) {
			return (hour - 16.0f) / 6.0f;
		}

		if (hour >= 22.0f || hour <= 4.0f) {
			return 1.0f;
		}

		return 1.0f - ((hour -4.0f) / 6.0f);
	}

	struct SunVibe {
		Vec3f direction;
		Vec3f colour;
	};

	SunVibe computeCycle (
		float hour,
		float nightMix,
		Vec3f const& baseSunDir,
		Vec3f const& baseSunColour
	) {
		float const angle = ((hour - 6.0f) / 12.0f) * std::numbers::pi_v<float>;

		Vec3f dir{
			std::cos(angle),
			std::sin(angle),
			baseSunDir.z
		};

		float const lenSq = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
		float const len = 1.0f / std::sqrt(lenSq);
		dir.x *= len;
		dir.y *= len;
		dir.z *= len;

		float const dayFactor = 1.0f - nightMix;
		float const hfactor = std::clamp(std::sin(angle), 0.0f, 1.0f);
		float const intensity = dayFactor * (0.25f + 0.75f * hfactor);

		SunVibe out{};
		out.direction = dir;
		out.colour = Vec3f {
			baseSunColour.x * intensity,
			baseSunColour.y * intensity,
			baseSunColour.z * intensity
		};
		return out;
	};

	inline GLuint load_background(std::array<std::string, 6> const& faces) {
		stbi_set_flip_vertically_on_load( false );

		GLuint box = 0;
		glGenTextures( 1, &box );
		glBindTexture( GL_TEXTURE_CUBE_MAP, box );

		for (int i = 0; i < 6; ++i) {
			int w, h, channel = 0;

			stbi_uc* data = stbi_load(faces[static_cast<std::size_t>(i)].c_str(), &w, &h, &channel, 4);

			if (!data) {
				glDeleteTextures(1, &box);
				throw Error("no flipping skybox bro");
			}

			glTexImage2D( GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
			stbi_image_free( data );
		}
		glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR );
		glGenerateMipmap( GL_TEXTURE_CUBE_MAP );
		
		glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
		glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
		glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE );

		glBindTexture( GL_TEXTURE_CUBE_MAP, 0 );
		return box;
	}

	struct hutShape {
		std::vector<Vec3f> positions;
		std::vector<Vec3f> normals;
		std::vector<Vec2f> texcoords;
	};

	inline Vec3f mat44_to_vec3f( Mat44f const& m, Vec3f const& p ) {
		float const* temp = m.data();
		return Vec3f {
			temp[0] * p.x + temp[1] * p.y + temp[2] * p.z + temp[3],
			temp[4] * p.x + temp[5] * p.y + temp[6] * p.z + temp[7],
			temp[8] * p.x + temp[9] * p.y + temp[10] * p.z + temp[11]
		};
	}

	inline Vec3f mat33_to_vec3f( Mat33f const& m, Vec3f const& p ) {
		float const* temp = m.data();
		return normalize( Vec3f {
			temp[0] * p.x + temp[1] * p.y + temp[2] * p.z,
			temp[3] * p.x + temp[4] * p.y + temp[5] * p.z,
			temp[6] * p.x + temp[7] * p.y + temp[8] * p.z
		} );
	}

	inline void changeTri(
		hutShape& out,
		Vec3f const& p0,
		Vec3f const& p1,
		Vec3f const& p2,
		Mat44f const& partTransform
	) {
		Vec3f const faceNormal = normalize( cross ( p1 -  p0 , p2 - p0 ) );
		Mat33f const norMat = transpose( invert( mat44_to_mat33 ( partTransform ) ) );

		Vec3f const pts[3] = { p0, p1, p2 };
		Vec3f const nrm = normalize( norMat * faceNormal);

		for ( int i = 0; i < 3; ++i) {
			out.positions.push_back(mat44_to_vec3f( partTransform, pts[i]) );
			out.normals.push_back( nrm );
			out.texcoords.push_back( Vec2f{ 0.f, 0.f } );
		}
	}

	inline void box_creator( hutShape& out, Mat44f const& partTransform ) {
		float const x0 = -0.5f, x1 = 0.5f;
		float const y0 = 0.0f, y1 = 1.0f;
		float const z0 = -0.5f, z1 = 0.5f;

		// +Z
		changeTri(out, {x0, y0, z1}, { x1, y0, z1}, { x1, y1, z1}, partTransform);
		changeTri(out, {x0, y0, z1}, { x1, y1, z1}, { x0, y1, z1}, partTransform);

		// -Z
		changeTri(out, {x1, y0, z0}, { x0, y0, z0}, { x0, y1, z0}, partTransform);
		changeTri(out, {x1, y0, z0}, { x0, y1, z0}, { x1, y1, z0}, partTransform);

		// +X
		changeTri(out, {x1, y0, z1}, { x1, y0, z0}, { x1, y1, z0}, partTransform);
		changeTri(out, {x1, y0, z1}, { x1, y1, z0}, { x1, y1, z1}, partTransform);

		// -X
		changeTri(out, {x0, y0, z0}, { x0, y0, z1}, { x0, y1, z1}, partTransform);
		changeTri(out, {x0, y0, z0}, { x0, y1, z1}, { x0, y1, z0}, partTransform);

		// +Y
		changeTri(out, {x0, y1, z1}, { x1, y1, z1}, { x1, y1, z0}, partTransform);
		changeTri(out, {x0, y1, z1}, { x1, y1, z0}, { x0, y1, z0}, partTransform);

		// -Y
		changeTri(out, {x0, y0, z0}, { x1, y0, z0}, { x1, y0, z1}, partTransform);
		changeTri(out, {x0, y0, z0}, { x1, y0, z1}, { x0, y0, z1}, partTransform);
	}

	inline void prism_creator( hutShape& out, Mat44f const& partTransform) {
		float const xL = -0.5f, xR = 0.5f, xM = 0.0f;
		float const yB = 0.0f, yT = 1.0f;
		float zF = 0.5f, zK = -0.5f;

		// front tri
		changeTri(out, {xL, yB, zF}, { xR, yB, zF}, { xM, yT, zF}, partTransform);
		// back tri
		changeTri(out, {xR, yB, zK}, { xL, yB, zK}, { xM, yT, zK}, partTransform);

		// right slope
		changeTri(out, {xR, yB, zF}, { xR, yB, zK}, { xM, yT, zK}, partTransform);
		changeTri(out, {xR, yB, zF}, { xM, yT, zK}, { xM, yT, zF}, partTransform);

		// left slope
		changeTri(out, {xL, yB, zF}, { xM, yT, zF}, { xM, yT, zK}, partTransform);
		changeTri(out, {xL, yB, zF}, { xM, yT, zK}, { xL, yB, zK}, partTransform);

		// bottom broski
		changeTri(out, {xL, yB, zK}, { xR, yB, zK}, { xR, yB, zF}, partTransform);
		changeTri(out, {xL, yB, zK}, { xR, yB, zF}, { xL, yB, zF}, partTransform);
	}

	inline void cylinder_creator( hutShape& out, Mat44f const& partTransform, int segments = 20) {
		float const r = 0.5f;
		float const twoPi = 2.0f * std::numbers::pi_v<float>;
		
		for ( int i = 0; i < segments; ++i) {
			float const a0 = (static_cast<float>( i ) / segments) * twoPi;
			float const a1 = (static_cast<float>( i + 1 ) / segments) * twoPi;

			float const c0 = std::cos( a0 ), s0 = std::sin ( a0 );
			float const c1 = std::cos( a1 ), s1 = std::sin ( a1 );

			Vec3f const b0{ c0 * r, 0.0f, s0 * r};
			Vec3f const b1{ c1 * r, 0.0f, s1 * r};
			Vec3f const t0{ c0 * r, 1.0f, s0 * r};
			Vec3f const t1{ c1 * r, 1.0f, s1 * r};

			// side
			changeTri(out, b0, t1, b1, partTransform);
			changeTri(out, b0, t0, t1, partTransform);

			// top
			changeTri(out, Vec3f{0.0f, 1.0f, 0.0f}, t0, t1, partTransform);

			// bottom
			changeTri(out, Vec3f{0.0f, 0.0f, 0.0f}, b1, b0, partTransform);
		}
	}

	struct hutBasics {
		float wallW = 6.0f;
		float wallH = 3.5f;
		float wallD = 5.0f;
		float roofH = 2.2f;
		float roofOverhangXZ = 0.4f;
	};

	inline ModelAsset creation_hut( hutBasics const& s, GLuint fallbackWhiteTex) {
		ModelAsset hut{};
		Vec3f wood = {0.588, 0.435, 0.200};

		// building
		hutShape gbuild;
		Mat44f mbuild = make_translation( { 0.0f, 0.0f, 0.0f } ) * make_scaling( s.wallW, s.wallH, s.wallD );
		box_creator( gbuild, mbuild);

		MeshPart partbuild = build_mesh_part( gbuild.positions, gbuild.normals, gbuild.texcoords, -1, {}, "" );
		partbuild.diffuseTex = fallbackWhiteTex;
		partbuild.Ka = Vec3f{ 0.25f, 0.22f, 0.18f };
		partbuild.Kd = wood;
		partbuild.Ks = Vec3f{ 0.10f, 0.10f, 0.10f };
		partbuild.Ns = 16.f;
		hut.parts.push_back( partbuild );

		// roof

		hutShape groof;
		Mat44f mroof = make_translation( { 0.f, s.wallH, 0.f } )
			* make_scaling( s.wallW + s.roofOverhangXZ, s.roofH, s.wallD + s.roofOverhangXZ );
		prism_creator( groof, mroof );

		MeshPart partroof = build_mesh_part( groof.positions, groof.normals, groof.texcoords, -1, {}, "" );
		partroof.diffuseTex = fallbackWhiteTex;
		partroof.Ka = Vec3f{ 0.22f, 0.10f, 0.08f };
		partroof.Kd = wood; // terracotta roof
		partroof.Ks = Vec3f{ 0.20f, 0.20f, 0.20f };
		partroof.Ns = 32.f;
		hut.parts.push_back( partroof );


		// chimney
		// Roof spans x in [-halfSpanX, +halfSpanX], peaking at x = 0 (y = wallH + roofH)
		// and reaching y = wallH at |x| = halfSpanX.

		float const halfSpanX = 0.5f * ( s.wallW + s.roofOverhangXZ );
		float const chimX = 0.45f * halfSpanX;
		float const chimZ = -0.3f * s.wallD;
		float const roofYAtX = s.wallH + s.roofH * ( 1.0f - std::abs( chimX ) / halfSpanX );
		float const chimRadius = 0.42f;
		float const chimHeight = ( s.wallH + s.roofH + 1.1f ) - ( roofYAtX - 0.35f );

		hutShape gchim;
		Mat44f mchim = make_translation( { chimX, roofYAtX - 0.35f, chimZ } )
			* make_scaling( chimRadius * 2.0f, chimHeight, chimRadius * 2.0f );
		cylinder_creator( gchim, mchim, 20 );

		MeshPart partchim = build_mesh_part( gchim.positions, gchim.normals, gchim.texcoords, -1, {}, "" );
		partchim.diffuseTex = fallbackWhiteTex;
		partchim.Ka = Vec3f{ 0.18f, 0.15f, 0.14f };
		partchim.Kd = Vec3f{ 0.55f, 0.45f, 0.40f }; // brick/stone chimney
		partchim.Ks = Vec3f{ 0.08f, 0.08f, 0.08f };
		partchim.Ns = 12.f;
		hut.parts.push_back( partchim );


		// 4 & 5. Two windows on the front wall (+Z) (Box #2 and Box #3)
		float const winW = 1.1f;
		float const winH = 1.0f;
		float const winDepth = 0.18f;
		float const winY = 0.38f * s.wallH;
		float const winZ = 0.5f * s.wallD + 0.5f * winDepth - 0.03f; // slightly proud of front wall
		float const winOffsetsX[2] = { -0.25f * s.wallW, 0.25f * s.wallW };

		for( float wx : winOffsetsX ) {
			hutShape gwindow;
			Mat44f mwindow = make_translation( { wx, winY, winZ } )
				* make_scaling( winW, winH, winDepth );
			box_creator( gwindow, mwindow );

			MeshPart partwindow = build_mesh_part( gwindow.positions, gwindow.normals, gwindow.texcoords, -1, {}, "" );
			partwindow.diffuseTex = fallbackWhiteTex;
			partwindow.Ka = Vec3f{ 0.14f, 0.22f, 0.28f };
			partwindow.Kd = Vec3f{ 0.46f, 0.74f, 0.90f }; // light glass-blue window
			partwindow.Ks = Vec3f{ 0.55f, 0.55f, 0.55f };
			partwindow.Ns = 64.f;
			hut.parts.push_back( partwindow );
		}

		return hut;
	}
}

int main( int aArgc, char* aArgv[] ) try
{
	// Load runtime configuration
	RuntimeConfig const config = load_configuration( aArgc, aArgv );

	// Initialize GLFW
	if( GLFW_TRUE != glfwInit() )
	{
		char const* msg = nullptr;
		int ecode = glfwGetError( &msg );
		throw Error( "glfwInit() failed with '{}' ({})", msg, ecode );
	}

	// Ensure that we call glfwTerminate() at the end of the program.
	GLFWCleanupHelper cleanupHelper;

	// Configure GLFW and create window
	glfwSetErrorCallback( &glfw_callback_error_ );

	glfwWindowHint( GLFW_SRGB_CAPABLE, GLFW_TRUE );
	glfwWindowHint( GLFW_DOUBLEBUFFER, GLFW_TRUE );

	glfwWindowHint( GLFW_SCALE_FRAMEBUFFER, GLFW_FALSE ); // Disable content scaling for now (e.g., retina displays)

#	if !defined(__APPLE__)
	// Most platforms will support OpenGL 4.3
	glfwWindowHint( GLFW_CONTEXT_VERSION_MAJOR, 4 );
	glfwWindowHint( GLFW_CONTEXT_VERSION_MINOR, 3 );
#	else // defined(__APPLE__)
	// Apple has at most OpenGL 4.1, so don't ask for something newer.
	glfwWindowHint( GLFW_CONTEXT_VERSION_MAJOR, 4 );
	glfwWindowHint( GLFW_CONTEXT_VERSION_MINOR, 1 );
#	endif // ~ __APPLE__

	glfwWindowHint( GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE );
	glfwWindowHint( GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE );

	glfwWindowHint( GLFW_DEPTH_BITS, 24 );

#	if !defined(NDEBUG)
	// When building in debug mode, request an OpenGL debug context. This
	// enables additional debugging features. However, this can carry extra
	// overheads. We therefore do not do this for release builds.
	glfwWindowHint( GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE );
#	endif // ~ !NDEBUG

	GLFWwindow* window = glfwCreateWindow(
		config.window.initialWidth,
		config.window.initialHeight,
		cfg::kWindowTitle,
		nullptr, nullptr
	);

	if( !window )
	{
		char const* msg = nullptr;
		int ecode = glfwGetError( &msg );
		throw Error( "glfwCreateWindow() failed with '{}' ({})", msg, ecode );
	}

	GLFWWindowDeleter windowDeleter{ window };

	// Get actual framebuffer size.
	int iwidth, iheight;
	glfwGetFramebufferSize( window, &iwidth, &iheight );

	// Local resources

	// Set up event handling
	InputState istate{};

	glfwSetWindowUserPointer( window, &istate );

	glfwSetKeyCallback( window, &glfw_callback_key_ );
	glfwSetCursorPosCallback( window, &glfw_callback_motion_ );

	// Set up drawing stuff
	glfwMakeContextCurrent( window );
	glfwSwapInterval( 1 ); // V-Sync is on.

	// Initialize GLAD
	// This will load the OpenGL API. We mustn't make any OpenGL calls before this!
	if( !gladLoadGLLoader( (GLADloadproc)&glfwGetProcAddress ) )
		throw Error( "gladLoadGLLoader() failed - cannot load GL API!" );

	std::print( "RENDERER {}\n", (char const*)glGetString( GL_RENDERER ) );
	std::print( "VENDOR {}\n", (char const*)glGetString( GL_VENDOR ) );
	std::print( "VERSION {}\n", (char const*)glGetString( GL_VERSION ) );
	std::print( "SHADING_LANGUAGE_VERSION {}\n", (char const*)glGetString( GL_SHADING_LANGUAGE_VERSION ) );

	// Debug output
#	if !defined(NDEBUG)
	setup_gl_debug_output();
#	endif // ~ !NDEBUG

	// Global GL state
	OGL_CHECKPOINT_ALWAYS();

	glEnable( GL_FRAMEBUFFER_SRGB );
	glEnable( GL_TEXTURE_CUBE_MAP_SEAMLESS );

	glClearColor( 0.2f, 0.2f, 0.2f, 0.0f );

	// TODO: global GL setup goes here

	glEnable( GL_DEPTH_TEST );
	glEnable( GL_FRAMEBUFFER_SRGB );
	glEnable( GL_TEXTURE_CUBE_MAP_SEAMLESS );
	glEnable( GL_CULL_FACE );
	
	OGL_CHECKPOINT_ALWAYS();

	glViewport( 0, 0, iwidth, iheight );

	// Other initialization & loading
	OGL_CHECKPOINT_ALWAYS();	

	Camera camera;
	camera.set_projection( make_perspective_projection( 
		config.camera.fov * std::numbers::pi_v<float> / 180.f,
		iwidth/float(iheight),
		config.camera.nearDist, config.camera.farDist 
	) );

	if( config.cameraFile ) {
		camera.load_from_file( config.cameraFile.value().c_str() );
	}

	auto file = rapidobj::ParseFile(config.scene.baseSceneOBJ);
	if (!rapidobj::Triangulate(file)) {
		throw Error("No triangles");
	};

	std::vector<Vec3f> positions;
	std::vector<Vec3f> normals;
	std::vector<Vec2f> texcoords;
	
	for (auto const& tri : file.shapes) {
		for ( auto id : tri.mesh.indices) {
			positions.emplace_back(Vec3f {
				file.attributes.positions[id.position_index * 3 + 0],
				file.attributes.positions[id.position_index * 3 + 1],
				file.attributes.positions[id.position_index * 3 + 2]
			});

			if (id.normal_index >= 0) {
				normals.emplace_back(Vec3f {
					file.attributes.normals[id.normal_index * 3 + 0],
					file.attributes.normals[id.normal_index * 3 + 1],
					file.attributes.normals[id.normal_index * 3 + 2]
				});
			} else {
				normals.emplace_back( Vec3f { 0.f, 1.f, 0.f });
			}

			if (id.texcoord_index >= 0) {
				texcoords.emplace_back(Vec2f {
					file.attributes.texcoords[id.texcoord_index * 2 + 0],
					file.attributes.texcoords[id.texcoord_index * 2 + 1]
				});
			} else {
				texcoords.emplace_back( Vec2f { 0.f, 0.f });
			}
		}
	}

	constexpr float kCubeVertices[] = {
		// -Z
		-1.f,  1.f, -1.f,  -1.f, -1.f, -1.f,   1.f, -1.f, -1.f,
		 1.f, -1.f, -1.f,   1.f,  1.f, -1.f,  -1.f,  1.f, -1.f,
		// -X
		-1.f, -1.f,  1.f,  -1.f, -1.f, -1.f,  -1.f,  1.f, -1.f,
		-1.f,  1.f, -1.f,  -1.f,  1.f,  1.f,  -1.f, -1.f,  1.f,
		// +X
		 1.f, -1.f, -1.f,   1.f, -1.f,  1.f,   1.f,  1.f,  1.f,
		 1.f,  1.f,  1.f,   1.f,  1.f, -1.f,   1.f, -1.f, -1.f,
		// +Z
		-1.f, -1.f,  1.f,  -1.f,  1.f,  1.f,   1.f,  1.f,  1.f,
		 1.f,  1.f,  1.f,   1.f, -1.f,  1.f,  -1.f, -1.f,  1.f,
		// +Y
		-1.f,  1.f, -1.f,   1.f,  1.f, -1.f,   1.f,  1.f,  1.f,
		 1.f,  1.f,  1.f,  -1.f,  1.f,  1.f,  -1.f,  1.f, -1.f,
		// -Y
		-1.f, -1.f, -1.f,  -1.f, -1.f,  1.f,   1.f, -1.f, -1.f,
		 1.f, -1.f, -1.f,  -1.f, -1.f,  1.f,   1.f, -1.f,  1.f
	};

	
	// TODO: load your resources (scene data, shader programs, ...) here

	ShaderProgram prog( {
		{ GL_VERTEX_SHADER, config.scene.defaultVertShader },
		{ GL_FRAGMENT_SHADER, config.scene.defaultFragShader }
	} );
	GLuint pid = prog.programId();



	GLuint positionVBO = 0;
	glGenBuffers( 1, &positionVBO );
	glBindBuffer( GL_ARRAY_BUFFER, positionVBO );
	glBufferData( GL_ARRAY_BUFFER, positions.size() * sizeof(Vec3f), positions.data(), GL_STATIC_DRAW );

	GLuint NormalVBO = 0;
	glGenBuffers( 1, &NormalVBO );
	glBindBuffer( GL_ARRAY_BUFFER, NormalVBO );
	glBufferData( GL_ARRAY_BUFFER, normals.size() * sizeof(Vec3f), normals.data(), GL_STATIC_DRAW );

	GLuint texCoordVBO = 0;
	glGenBuffers( 1, &texCoordVBO );
	glBindBuffer( GL_ARRAY_BUFFER, texCoordVBO );
	glBufferData( GL_ARRAY_BUFFER, texcoords.size() * sizeof(Vec2f), texcoords.data(), GL_STATIC_DRAW );

	GLuint vao = 0;
	glGenVertexArrays( 1, &vao );
	glBindVertexArray( vao );

	glBindBuffer( GL_ARRAY_BUFFER, positionVBO );
	glVertexAttribPointer(
		0, // location 0 in vertex shader
		3, GL_FLOAT, GL_FALSE, 0, 0 );

	glBindBuffer( GL_ARRAY_BUFFER, NormalVBO );
	glVertexAttribPointer(
		1, // location 1 in vertex shader
		3, GL_FLOAT, GL_FALSE, 0, 0 );

	glBindBuffer( GL_ARRAY_BUFFER, texCoordVBO );
	glVertexAttribPointer( 
		2,
		2, GL_FLOAT, GL_FALSE, 0, 0 );
	
	glEnableVertexAttribArray( 0 );
	glEnableVertexAttribArray( 1 );
	glEnableVertexAttribArray( 2 );

	glBindVertexArray( 0 );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );
	
	std::size_t const vertexCount = positions.size();

	glDeleteBuffers( 1, &positionVBO);
	glDeleteBuffers( 1, &NormalVBO);
	glDeleteBuffers( 1, &texCoordVBO);

	stbi_set_flip_vertically_on_load( true );
	int channels, texH, texW;
	std::string kd = "assets/cw3/" + file.materials[0].diffuse_texname;

	stbi_uc* ptr = stbi_load(kd.c_str(), &texW, &texH, &channels, 4); // location 0 as its a vector

	if ( !ptr ) {
		throw Error( "stbi load {}: {}", kd, stbi_failure_reason() );
	}
	//FragColour = vec4(albedo * vec3(intensity), 1.0);
	constexpr int kMaxPointLights = 6;
	GLint locPtPos[kMaxPointLights];
	GLint locPtCol[kMaxPointLights];
	
	Vec3f Ka{1.f, 1.f, 1.f };
	Vec3f Kd{1.f, 1.f, 1.f };
	Vec3f Ks{0.f, 1.f, 1.f };
	float Ns = 1.f;
	auto const& m = file.materials[0];
	Ka = Vec3f { m.ambient[0], m.ambient[1], m.ambient[2] };
	Kd = Vec3f { m.diffuse[0], m.diffuse[1], m.diffuse[2] };
	Ks = Vec3f { m.specular[0], m.specular[1], m.specular[2] };
	Ns = m.shininess;

	for ( int i = 0; i < kMaxPointLights; ++i) {
		std::string const prefix = "uPointLights[" + std::to_string( i ) + "]";
		std::string const namePos = prefix + ".position";
		std::string const nameCol = prefix + ".colour";
		locPtPos[i] = glGetUniformLocation( pid, namePos.c_str() );
		locPtCol[i] = glGetUniformLocation( pid, nameCol.c_str() );
	}


	std::vector<ModelAsset> extraModels;
	extraModels.reserve( config.scene.extraOBJ.size() );
	for (auto const& extraPath: config.scene.extraOBJ) {
		extraModels.push_back( load_model_asset( extraPath, "assets/cw3/"));
	}

	GLuint tex = 0;
	glGenTextures( 1, &tex );
	glBindTexture( GL_TEXTURE_2D, tex );

	glTexImage2D( GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, texW, texH, 0, GL_RGBA, GL_UNSIGNED_BYTE, ptr );

	stbi_image_free( ptr );

	glGenerateMipmap( GL_TEXTURE_2D );

	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR );
	
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	
	glTexParameterf( GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 6.f );

	GLuint boxVAO = 0;
	GLuint boxVBO = 0;
	ShaderProgram boxProg( {
		{ GL_VERTEX_SHADER, "assets/shaders/skybox.vert" },
		{ GL_FRAGMENT_SHADER, "assets/shaders/skybox.frag" }
	} );
	GLuint bpid = boxProg.programId();
	GLint locProjCam = glGetUniformLocation( pid, "uProjCameraWorld" );
	GLint locModel   = glGetUniformLocation( pid, "uModel" );
	GLint locCameraPos = glGetUniformLocation( pid, "uCameraPos" );
	GLint locSunDir = glGetUniformLocation( pid, "uSunDirection" );
	GLint locSunColour = glGetUniformLocation( pid, "uSunColour" );
	GLint locSceneAmbient = glGetUniformLocation( pid, "uSceneAmbient" );
	GLint locKa = glGetUniformLocation( pid, "uKa" );
	GLint locKd = glGetUniformLocation( pid, "uKd" );
	GLint locKs = glGetUniformLocation( pid, "uKs" );
	GLint locShininess = glGetUniformLocation( pid, "uShininess" );
	GLint locNumptLights = glGetUniformLocation( pid, "uNumPoint" );

	GLint locProView = glGetUniformLocation( bpid, "uProjRotView" );
	GLint locBox = glGetUniformLocation( bpid, "uSkybox" );
	GLint locNightBox = glGetUniformLocation( bpid, "uNightbox" );
	GLint locNightMix = glGetUniformLocation( bpid, "uNightMix");
	GLuint dayBox = 0;
	GLuint nightBox = 0;
	bool const needethCube = config.features.skybox || config.features.reflections || config.features.dayNightCycle;
	if ( needethCube ) {
		glGenVertexArrays( 1, &boxVAO );
		glGenBuffers( 1, &boxVBO );
		glBindVertexArray( boxVAO );
		glBindBuffer( GL_ARRAY_BUFFER, boxVBO );
		glBufferData( GL_ARRAY_BUFFER, sizeof( kCubeVertices ), kCubeVertices, GL_STATIC_DRAW );
		glVertexAttribPointer( 0, 3, GL_FLOAT, GL_FALSE, 0, nullptr );
		glEnableVertexAttribArray( 0 );
		glBindVertexArray( 0 );
		glBindBuffer( GL_ARRAY_BUFFER, 0 );

		dayBox = load_background(config.scene.skybox);
		if (config.features.dayNightCycle) {
			nightBox = load_background(config.scene.nightbox);
		}

	}

	ShaderProgram reflectProg( {
		{ GL_VERTEX_SHADER, "assets/shaders/reflect.vert" },
		{ GL_FRAGMENT_SHADER, "assets/shaders/reflect.frag" }
	} );
	GLuint rpid = reflectProg.programId();

	GLint locProjCamBox = glGetUniformLocation( rpid, "uProjCameraWorld" );
	GLint locModelBox   = glGetUniformLocation( rpid, "uModel" );

	GLint locCameraPosBox = glGetUniformLocation( rpid, "uCameraPos" );
	GLint locSunDirBox = glGetUniformLocation( rpid, "uSunDirection" );
	GLint locSunColourBox = glGetUniformLocation( rpid, "uSunColour" );
	GLint locSceneAmbientBox = glGetUniformLocation( rpid, "uSceneAmbient" );
	GLint locKaBox = glGetUniformLocation( rpid, "uKa" );
	GLint locKdBox = glGetUniformLocation( rpid, "uKd" );
	GLint locKsBox = glGetUniformLocation( rpid, "uKs" );
	GLint locShininessBox = glGetUniformLocation( rpid, "uShininess" );
	GLint locDiffuseMapBox = glGetUniformLocation( rpid, "uDiffuseMap");
	GLint locSkyBoxBox = glGetUniformLocation( rpid, "uSkybox");
	GLint locEnableReflectionBox = glGetUniformLocation( rpid, "uEnableReflection");
	GLint locNightBoxBox = glGetUniformLocation( rpid, "uNightbox");
	GLint locNightMixBox = glGetUniformLocation( rpid, "uNightMix");

	GLint locNumptLightsBox = glGetUniformLocation( rpid, "uNumPoint" );
	GLint locPtPosBox[kMaxPointLights];
	GLint locPtColBox[kMaxPointLights];
	for ( int i = 0; i < kMaxPointLights; ++i) {
		std::string const prefix = "uPointLights[" + std::to_string( i ) + "]";
		locPtPosBox[i] = glGetUniformLocation( rpid, (prefix + ".position").c_str());
		locPtColBox[i] = glGetUniformLocation( rpid,(prefix + ".colour").c_str());
	}

	ModelAsset customHut{};
	GLuint whiteTex = 0;
	Mat44f hutModel;
	if (config.features.customModel) {
		glGenTextures( 1, &whiteTex );
		glBindTexture( GL_TEXTURE_2D, whiteTex);
		unsigned char const whitePx[4] = { 255, 255, 255, 255};
		glTexImage2D( GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePx);
		glBindTexture( GL_TEXTURE_2D, 0 );

		customHut = creation_hut( hutBasics{}, whiteTex);

		auto const& cm = config.scene.customModel;
		Mat44f rotXYZ = make_rotation_x( cm.rotationX ) * (make_rotation_y ( cm.rotationY) * make_rotation_z( cm.rotationZ));

		constexpr float kScale = 0.1f;
		hutModel = make_translation( cm.position ) * rotXYZ * make_scaling( kScale, kScale, kScale);
		
	}

	ShaderProgram waterProg( {
		{ GL_VERTEX_SHADER, "assets/shaders/water.vert" },
		{ GL_FRAGMENT_SHADER, "assets/shaders/water.frag" }
	} );
	GLuint wpid = waterProg.programId();

	GLint locWProjCam = glGetUniformLocation( wpid, "uProjCameraWorld" );
	GLint locWModel = glGetUniformLocation( wpid, "uModel" );
	GLint locWCameraPos = glGetUniformLocation( wpid, "uCameraPos" );
	GLint locWSunDir = glGetUniformLocation( wpid, "uSunDirection" );
	GLint locWSunColour = glGetUniformLocation( wpid, "uSunColour" );
	GLint locWAmbient = glGetUniformLocation( wpid, "uSceneAmbient" );
	GLint locWKa = glGetUniformLocation( wpid, "uKa" );
	GLint locWKd = glGetUniformLocation( wpid, "uKd" );
	GLint locWKs = glGetUniformLocation( wpid, "uKs" );
	GLint locWShininess = glGetUniformLocation( wpid, "uShininess" );
	GLint locWDiffuseMap = glGetUniformLocation( wpid, "uDiffuseMap" );
	GLint locWSkybox = glGetUniformLocation( wpid, "uSkybox" );
	GLint locWNightbox = glGetUniformLocation( wpid, "uNightbox" );
	GLint locWNightMix = glGetUniformLocation( wpid, "uNightMix" );
	GLint locWTime = glGetUniformLocation( wpid, "uTime" );
	GLint locWNumPoint = glGetUniformLocation( wpid, "uNumPoint" );

	GLint locWPtPosBox[kMaxPointLights];
	GLint locWPtColBox[kMaxPointLights];
	for ( int i = 0; i < kMaxPointLights; ++i) {
		std::string const prefix = "uPointLights[" + std::to_string( i ) + "]";
		locWPtPosBox[i] = glGetUniformLocation( wpid, (prefix + ".position").c_str());
		locWPtColBox[i] = glGetUniformLocation( wpid, (prefix + ".colour").c_str());
	}

	OGL_CHECKPOINT_ALWAYS();

	// Main loop
	auto last = Clock::now();
	float dayNightPhase = 0.0f;

	while( !glfwWindowShouldClose( window ) )
	{
		// Check if window was resized.
		{
			int nwidth, nheight;
			glfwGetFramebufferSize( window, &nwidth, &nheight );

			if( 0 == nwidth || 0 == nheight )
			{
				// Window minimized? Pause until it is unminimized.
				// This is a bit of a hack.
				do
				{
					glfwWaitEvents();
					glfwGetFramebufferSize( window, &nwidth, &nheight );
				} while( 0 == nwidth || 0 == nheight );
			}

			if( iwidth != nwidth || iheight != nheight )
			{
				camera.set_projection( make_perspective_projection( 
					config.camera.fov * std::numbers::pi_v<float> / 180.f,
					nwidth/float(nheight),
					config.camera.nearDist, config.camera.farDist 
				) );

				glViewport( 0, 0, nwidth, nheight );

				iwidth = nwidth;
				iheight = nheight;
			}
		}

		// Update state
		auto const now = Clock::now();
		float dt = std::chrono::duration_cast<Secondsf>(now-last).count();
		last = now;
		
		update_from_input( istate, camera, dt );
		
		//TODO: update state

		float const nightMix = datime(
			dayNightPhase,
			dt,
			config.features.dayNightCycle,
			istate.timePause
		);
		float const currentHour = dayNightPhase * 24.0f;

		SunVibe activeSun{
			config.scene.sunDirection,
			config.scene.sunColor
		};
		if (config.features.dayNightCycle) {
			activeSun = computeCycle(
				currentHour,
				nightMix,
				config.scene.sunDirection,
				config.scene.sunColor
			);
		}

		Mat44f world2Camera = camera.world_to_camera();
		float const* m = world2Camera.data();

		float tx = m[0 * 4 + 3];
		float ty = m[1 * 4 + 3];
		float tz = m[2 * 4 + 3];

		float camX = -(m[0 * 4 + 0] * tx + m[1 * 4 + 0] * ty + m[2 * 4 + 0] * tz);
		float camY = -(m[0 * 4 + 1] * tx + m[1 * 4 + 1] * ty + m[2 * 4 + 1] * tz);
		float camZ = -(m[0 * 4 + 2] * tx + m[1 * 4 + 2] * ty + m[2 * 4 + 2] * tz);

		// Draw scene
		OGL_CHECKPOINT_DEBUG();

		//TODO: draw frame
		glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT );


		Mat44f objmodel2World = make_translation( {0.f, 0.f, 0.f } );
		Mat44f projectCameraWorld = camera.projection() * world2Camera;
		int const numPointLights = static_cast<int>(
			std::min<std::size_t>( config.scene.lights.size(), kMaxPointLights )
		);
		float const activeNightMix = config.features.dayNightCycle ? nightMix : 0.0f;
		GLuint const effientNightBox = (nightBox != 0 ) ? nightBox : dayBox;

		if (config.features.waterReflections && dayBox != 0) {
			glUseProgram( wpid );
			glUniformMatrix4fv( locWModel, 1 , GL_TRUE, objmodel2World.data() );
			glUniformMatrix4fv( locWProjCam, 1, GL_TRUE, projectCameraWorld.data() );
			glUniform3f( locWCameraPos, camX, camY, camZ);
			glUniform3fv( locWSunDir, 1, &activeSun.direction.x );
			glUniform3fv( locWSunColour, 1, &activeSun.colour.x );
			glUniform3fv( locWAmbient, 1, &config.scene.sceneAmbient.x );
			glUniform1i( locWNumPoint, numPointLights );

			glUniform3fv( locWKa, 1, Ka.data());
			glUniform3fv( locWKd, 1, Kd.data());
			glUniform3fv( locWKs, 1, Ks.data());
			glUniform1f( locWShininess, Ns);
			glUniform1f( locWNightMix, activeNightMix );
			glUniform1f( locWTime, currentHour);
			// glUniform1i( locWEnableReflection, (config.features.reflections && part.hasReflection) ? 1 : 0);

			for (int i = 0; i < numPointLights; ++i) {
				auto const& pt = config.scene.lights[static_cast<std::size_t>( i )];
				glUniform3fv( locWPtPosBox[i], 1, &pt.position.x );
				glUniform3fv( locWPtColBox[i], 1, &pt.color.x );
			}

			glActiveTexture( GL_TEXTURE0 );
			glBindTexture( GL_TEXTURE_2D, tex );
			glUniform1i( locWDiffuseMap, 0);

			glActiveTexture( GL_TEXTURE1 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, dayBox);
			glUniform1i( locWSkybox, 1 );

			glActiveTexture( GL_TEXTURE2 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, effientNightBox );
			glUniform1i( locWNightbox, 2 );

			glBindVertexArray( vao );
			glDrawArrays( GL_TRIANGLES, 0, static_cast<GLsizei>( vertexCount ) );

			glActiveTexture( GL_TEXTURE2 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, 0 );
			glActiveTexture( GL_TEXTURE1 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, 0 );
			glActiveTexture( GL_TEXTURE0 );
			glBindVertexArray( 0 );
			glUseProgram( 0 );
		} else {
			glUseProgram( pid );
			glUniformMatrix4fv( locModel, 1, GL_TRUE, objmodel2World.data() );
			glUniformMatrix4fv( locProjCam, 1, GL_TRUE, projectCameraWorld.data() );

			glUniform3f( locCameraPos, camX, camY, camZ);
			glUniform3fv( locSunDir, 1, &activeSun.direction.x );
			glUniform3fv( locSunColour, 1, &activeSun.colour.x );
			glUniform3fv( locSceneAmbient, 1, &config.scene.sceneAmbient.x );
			glUniform3fv( locKa, 1, Ka.data() );
			glUniform3fv( locKd, 1, Kd.data() );
			glUniform3fv( locKs, 1, Ks.data() );
			glUniform1f( locShininess, Ns );

			glUniform1i( locNumptLights, numPointLights );
			
			for (int i = 0; i < numPointLights; ++i) {
				auto const& pt = config.scene.lights[static_cast<std::size_t>( i )];
				glUniform3fv( locPtPos[i], 1, &pt.position.x );
				glUniform3fv( locPtCol[i], 1, &pt.color.x );
			}

			glActiveTexture( GL_TEXTURE0 );
			glBindTexture( GL_TEXTURE_2D, tex );
			glBindVertexArray( vao );
			glDrawArrays( GL_TRIANGLES, 0, static_cast<GLsizei>(vertexCount));

			glBindVertexArray( 0 );
			glUseProgram( 0 );
		}

		// Draw instanced extra objects

		bool const useReflectShader = config.features.reflections;

		if (useReflectShader) {
			glUseProgram( rpid );
			glUniformMatrix4fv( locModelBox, 1, GL_TRUE, objmodel2World.data() );
			glUniformMatrix4fv( locProjCamBox, 1, GL_TRUE, projectCameraWorld.data() );


			glUniform3f( locCameraPosBox, camX, camY, camZ);
			glUniform3fv( locSunDirBox, 1, &activeSun.direction.x );
			glUniform3fv( locSunColourBox, 1, &activeSun.colour.x );
			glUniform3fv( locSceneAmbientBox, 1, &config.scene.sceneAmbient.x );
			glUniform1i( locNumptLightsBox, numPointLights );

			for (int i = 0; i < numPointLights; ++i) {
				auto const& pt = config.scene.lights[static_cast<std::size_t>( i )];
				glUniform3fv( locPtPosBox[i], 1, &pt.position.x );
				glUniform3fv( locPtColBox[i], 1, &pt.color.x );
			}
			glUniform1i(locDiffuseMapBox, 0);

			glActiveTexture(GL_TEXTURE1);
			glBindTexture( GL_TEXTURE_CUBE_MAP, dayBox);
			glUniform1i(locSkyBoxBox, 1);
			
			glActiveTexture(GL_TEXTURE2);
			glBindTexture( GL_TEXTURE_CUBE_MAP, nightBox);
			glUniform1i(locNightBoxBox, 2);

			glUniform1f( locNightMixBox, activeNightMix);

		} else{
			glUseProgram( pid );
		}
		for( auto const& inst : config.scene.instances )
		{
			if( inst.extraObjectIndex < 0 ||
				static_cast<std::size_t>( inst.extraObjectIndex ) >= extraModels.size() )
			{
				continue;
			}

			ModelAsset const& model = extraModels[static_cast<std::size_t>( inst.extraObjectIndex )];

			// Rotation order required by spec: Rx * Ry * Rz
			Mat44f rotX = make_rotation_x( inst.rotationX );
			Mat44f rotY = make_rotation_y( inst.rotationY );
			Mat44f rotZ = make_rotation_z( inst.rotationZ );
			Mat44f rotXYZ = rotX * ( rotY * rotZ );
			Mat44f instModel = make_translation( inst.position ) * rotXYZ;

			if (!useReflectShader) {
				glUniformMatrix4fv( locModel, 1, GL_TRUE, instModel.data() );
			} else {
				glUniformMatrix4fv( locModelBox, 1, GL_TRUE, instModel.data() );
			}

			for( auto const& part : model.parts )
			{
				glActiveTexture( GL_TEXTURE0 );
				glBindTexture( GL_TEXTURE_2D, part.diffuseTex );

				if (!useReflectShader) {
					glUniform3fv( locKa, 1, part.Ka.data() );
					glUniform3fv( locKd, 1, part.Kd.data() );
					glUniform3fv( locKs, 1, part.Ks.data() );
					glUniform1f( locShininess, part.Ns );
				} else {
					glUniform3fv( locKaBox, 1, part.Ka.data() );
					glUniform3fv( locKdBox, 1, part.Kd.data() );
					glUniform3fv( locKsBox, 1, part.Ks.data() );
					glUniform1f( locShininessBox, part.Ns );
					glUniform1i( locEnableReflectionBox, part.hasReflection ? 1 : 0);
				}

				glBindVertexArray( part.vao );
				glDrawArrays( GL_TRIANGLES, 0, part.vertexCount );
			}

		}
		if ( useReflectShader ) {

			glActiveTexture( GL_TEXTURE2 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, 0);

			glActiveTexture( GL_TEXTURE1 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, 0);

			glActiveTexture( GL_TEXTURE0 );
		}
		glBindVertexArray( 0 );
		glUseProgram( 0 );



		if (config.features.skybox ) {
			float const* rv = world2Camera.data();
			Mat44f rotOnly{
				rv[0], rv[1], rv[2], 0.f,
				rv[4], rv[5], rv[6], 0.f,
				rv[8], rv[9], rv[10], 0.f,
				0.f,    0.f,    0.f,    1.f
			};

			Mat44f projRot = camera.projection() * rotOnly;
			GLuint const effectiveNightBox = (nightBox != 0) ? nightBox : dayBox;
			float const activeNightMix = config.features.dayNightCycle ? nightMix : 0.0f;

			glDepthFunc( GL_LEQUAL );
			glDisable(GL_CULL_FACE);

			glUseProgram(bpid);
			glUniformMatrix4fv( locProView, 1, GL_TRUE, projRot.data());

			glActiveTexture( GL_TEXTURE0 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, dayBox);
			glUniform1i( locBox, 0);

			glActiveTexture( GL_TEXTURE1 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, effectiveNightBox);
			glUniform1i( locNightBox, 1);

			glUniform1f( locNightMix, activeNightMix );

			glBindVertexArray( boxVAO );
			glDrawArrays( GL_TRIANGLES, 0, 36);
			glBindVertexArray( 0 );

			glActiveTexture( GL_TEXTURE1 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, 0);

			glActiveTexture( GL_TEXTURE0 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, 0);

			glUseProgram( 0 );

			glEnable(GL_CULL_FACE);
			glDepthFunc( GL_LESS );
		}
		if (config.features.customModel) {
			glUseProgram( rpid );
			glDisable(GL_CULL_FACE);


			glUniformMatrix4fv( locModelBox, 1, GL_TRUE, hutModel.data() );
			glUniformMatrix4fv( locProjCamBox, 1, GL_TRUE, projectCameraWorld.data() );
			glUniform3f( locCameraPosBox, camX, camY, camZ);
			glUniform3fv( locSunDirBox, 1, &activeSun.direction.x );
			glUniform3fv( locSunColourBox, 1, &activeSun.colour.x );
			glUniform3fv( locSceneAmbientBox, 1, &config.scene.sceneAmbient.x );
			glUniform1i( locNumptLightsBox, numPointLights );

			for (int i = 0; i < numPointLights; ++i) {
				auto const& pt = config.scene.lights[static_cast<std::size_t>( i )];
				glUniform3fv( locPtPosBox[i], 1, &pt.position.x );
				glUniform3fv( locPtColBox[i], 1, &pt.color.x );
			}

			GLuint const effectiveNightBox = (nightBox != 0 ) ? nightBox : dayBox;
			glActiveTexture( GL_TEXTURE1); 
			glBindTexture( GL_TEXTURE_CUBE_MAP, dayBox );
			glUniform1i( locSkyBoxBox , 1 );

			glActiveTexture( GL_TEXTURE2 ); 
			glBindTexture( GL_TEXTURE_CUBE_MAP, effectiveNightBox );
			glUniform1i( locNightBoxBox , 2 );

			glUniform1f( locNightMixBox, activeNightMix );

			for ( auto const& part : customHut.parts ) {
				glActiveTexture( GL_TEXTURE0 );
				glBindTexture( GL_TEXTURE_2D, part.diffuseTex );
				glUniform1i( locDiffuseMapBox, 0);
				glUniform3fv( locKaBox, 1, part.Ka.data());
				glUniform3fv( locKdBox, 1, part.Kd.data());
				glUniform3fv( locKsBox, 1, part.Ks.data());
				glUniform1f( locShininessBox, part.Ns);
				glUniform1i( locEnableReflectionBox, (config.features.reflections && part.hasReflection) ? 1 : 0);

				glBindVertexArray( part.vao );
				
				glDrawArrays( GL_TRIANGLES, 0, part.vertexCount );

			}

			glActiveTexture( GL_TEXTURE2 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, 0 );
			glActiveTexture( GL_TEXTURE1 );
			glBindTexture( GL_TEXTURE_CUBE_MAP, 0 );
			glActiveTexture( GL_TEXTURE0 );

			glBindVertexArray( 0 );
			glUseProgram( 0 );

			glEnable(GL_CULL_FACE);
		}


		OGL_CHECKPOINT_DEBUG();

		// Display results
		glfwSwapBuffers( window );

		// Let GLFW process events
		glfwPollEvents();
	}

	// Cleanup.
	//TODO: additional cleanup

	glDeleteVertexArrays( 1, &vao );
	
	glDeleteTextures(1, &tex );
	if (whiteTex != 0 ) {
		glDeleteTextures( 1, &whiteTex);
		whiteTex = 0;
	}
	if (boxVAO != 0 ) {
		glDeleteVertexArrays( 1, &boxVAO);
		boxVAO = 0;
	}
	if (boxVBO != 0 ) {
		glDeleteVertexArrays( 1, &boxVBO);
		boxVBO = 0;
	}
	if (nightBox != 0) {
		glDeleteTextures(1, &nightBox);
		nightBox = 0;
	} 
	if (dayBox != 0 ){
		glDeleteTextures(1, &dayBox);
		dayBox = 0;
	}

	for ( auto& model : extraModels ) {
		destroy_model_asset( model );
	}
	extraModels.clear();
	destroy_model_asset( customHut );


	
	
	return 0;
}
catch( std::exception const& eErr )
{
	std::print( stderr, "Top-level Exception ({}):\n", typeid(eErr).name() );
	std::print( stderr, "{}\n", eErr.what() );
	std::print( stderr, "Bye.\n" );
	return 1;
}


namespace
{
	void glfw_callback_error_( int aErrNum, char const* aErrDesc )
	{
		std::print( stderr, "GLFW error: {} ({})\n", aErrDesc, aErrNum );
	}

	void glfw_callback_key_( GLFWwindow* aWindow, int aKey, int, int aAct, int )
	{
		if( GLFW_KEY_ESCAPE == aKey && GLFW_PRESS == aAct )
		{
			glfwSetWindowShouldClose( aWindow, GLFW_TRUE );
			return;
		}

		if( auto* state = static_cast<InputState*>(glfwGetWindowUserPointer( aWindow )) )
		{
			process_key( *state, aKey, aAct, aWindow );
			if (aKey == GLFW_KEY_P && aAct == GLFW_PRESS) {
				state->timePause = !state->timePause;
				return;
			}
		}

	}

	void glfw_callback_motion_( GLFWwindow* aWindow, double aX, double aY )
	{
		if( auto* state = static_cast<InputState*>(glfwGetWindowUserPointer( aWindow )) )
		{
			if( process_motion( *state, float(aX), float(aY), aWindow ) )
				return;
		}
	}
}


namespace
{
	GLFWCleanupHelper::~GLFWCleanupHelper()
	{
		glfwTerminate();
	}

	GLFWWindowDeleter::~GLFWWindowDeleter()
	{
		if( window )
			glfwDestroyWindow( window );
	}
}
