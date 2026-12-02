#version 430

layout (location = 0) in vec3 iPosition;
layout (location = 1) in vec3 aNormal;

uniform mat4 uModel;
uniform mat4 uProjCameraWorld;

out vec3 worldNormal;

void main()
{
    worldNormal = mat3(uModel) * aNormal;
    gl_Position = uProjCameraWorld * vec4(iPosition, 1.0);
}