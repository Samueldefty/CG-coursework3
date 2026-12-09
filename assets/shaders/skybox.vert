#version 430

layout ( location = 0 ) in vec3 aPosition;

uniform mat4 uProjRotView;

out vec3 oTexDirView;

void main()
{
    oTexDirView = aPosition;
    vec4 pos = uProjRotView * vec4(aPosition, 1.0);
    gl_Position = pos.xyww;
}
