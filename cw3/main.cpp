#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <print>
#include <numbers>
#include <typeinfo>
#include <stdexcept>
#include <string>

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

	struct GLFWCleanupHelper
	{
		~GLFWCleanupHelper();
	};
	struct GLFWWindowDeleter
	{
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

		Vec3f Ka { 0.f, 0.f, 0.f };
		Vec3f Kd { 1.f, 1.f, 1.f };
		Vec3f Ks { 0.f, 0.f, 0.f };
		float Ns = 1.f;
	};

	struct ModelAsset {
		std::vector<MeshPart> parts;
	};

	struct dalocs {
		std::vector<Vec3f> positions;
		std::vector<Vec3f> normals;
		std::vector<Vec2f> texcoords;
	};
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

	if( config.cameraFile )
	{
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

	
	// TODO: load your resources (scene data, shader programs, ...) here

	ShaderProgram prog( {
		{ GL_VERTEX_SHADER, config.scene.defaultVertShader },
		{ GL_FRAGMENT_SHADER, config.scene.defaultFragShader }
	} );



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
	
	Vec3f Ka{1.f, 1.f, 1.f };
	Vec3f Kd{1.f, 1.f, 1.f };
	Vec3f Ks{0.f, 1.f, 1.f };
	float Ns = 1.f;
	auto const& m = file.materials[0];
	Ka = Vec3f { m.ambient[0], m.ambient[1], m.ambient[2] };
	Kd = Vec3f { m.diffuse[0], m.diffuse[1], m.diffuse[2] };
	Ks = Vec3f { m.specular[0], m.specular[1], m.specular[2] };
	Ns = m.shininess;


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

	OGL_CHECKPOINT_ALWAYS();

	// Main loop
	auto last = Clock::now();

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
		GLuint pid = prog.programId();

		glUseProgram( pid );
		glActiveTexture( GL_TEXTURE0 );
		glBindTexture( GL_TEXTURE_2D, tex );
		glBindVertexArray( vao );

		Mat44f objmodel2World = make_translation( {0.f, 0.f, 0.f } );
		Mat44f projectCameraWorld = camera.projection() * world2Camera;


		GLint locProjCam = glGetUniformLocation( pid, "uProjCameraWorld" );
		GLint locModel   = glGetUniformLocation( pid, "uModel" );
		glUniformMatrix4fv( locModel, 1, GL_TRUE, objmodel2World.data() );
		glUniformMatrix4fv( locProjCam, 1, GL_TRUE, projectCameraWorld.data() );


		GLint locCameraPos = glGetUniformLocation( pid, "uCameraPos" );
		GLint locSunDir = glGetUniformLocation( pid, "uSunDirection" );
		GLint locSunColour = glGetUniformLocation( pid, "uSunColour" );
		GLint locSceneAmbient = glGetUniformLocation( pid, "uSceneAmbient" );
		GLint locKa = glGetUniformLocation( pid, "uKa" );
		GLint locKd = glGetUniformLocation( pid, "uKd" );
		GLint locKs = glGetUniformLocation( pid, "uKs" );
		GLint locShininess = glGetUniformLocation( pid, "uShininess" );
		glUniform3f( locCameraPos, camX, camY, camZ);
		glUniform3fv( locSunDir, 1, &config.scene.sunDirection.x );
		glUniform3fv( locSunColour, 1, &config.scene.sunColor.x );
		glUniform3fv( locSceneAmbient, 1, &config.scene.sceneAmbient.x );
		glUniform3fv( locKa, 1, Ka.data() );
		glUniform3fv( locKd, 1, Kd.data() );
		glUniform3fv( locKs, 1, Ks.data() );
		glUniform1f( locShininess, Ns );

		glDrawArrays( GL_TRIANGLES, 0, static_cast<GLsizei>(vertexCount));

		glBindVertexArray( 0 );
		glUseProgram( 0 );

		OGL_CHECKPOINT_DEBUG();

		// Display results
		glfwSwapBuffers( window );

		// Let GLFW process events
		glfwPollEvents();
	}

	// Cleanup.
	//TODO: additional cleanup

	glDeleteVertexArrays( 1, &vao );

	glDeleteBuffers( 1, &NormalVBO );
	glDeleteBuffers( 1, &positionVBO );
	glDeleteBuffers( 1, &texCoordVBO );
	
	glDeleteTextures(1, &tex );
	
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
			if( process_key( *state, aKey, aAct, aWindow ) )
				return;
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
