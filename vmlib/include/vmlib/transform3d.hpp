#ifndef TRANSFORM3D_HPP_5737C400_DBBB_49FA_B38A_80BC455B1D68
#define TRANSFORM3D_HPP_5737C400_DBBB_49FA_B38A_80BC455B1D68

// SOLUTION_TAGS: gl-(ex-[3456]|cw-3)

#include "stdtypes.hpp"

// Note: for simplicity, we define these only for 4x4 float matrices.

inline
Mat44f make_rotation_x( float aAngle ) noexcept
{
	float cos = std::cos(aAngle);
	float sin = std::sin(aAngle);
	return Mat44f{
		1.f, 0.f, 0.f, 0.f,
		0.f, cos, -sin, 0.f,
		0.f, sin, cos, 0.f,
		0.f, 0.f, 0.f, 1.f 
	}; // TODO: implement me
}


inline
Mat44f make_rotation_y( float aAngle ) noexcept
{
	float cos = std::cos(aAngle);
	float sin = std::sin(aAngle);
	return Mat44f{
		cos, 0.f, sin, 0.f,
		0.f, 1.f, 0.f, 0.f,
		-sin, 0.f, cos, 0.f,
		0.f, 0.f, 0.f, 1.f 
	};  // TODO: implement me
}

inline
Mat44f make_rotation_z( float aAngle ) noexcept
{
	float cos = std::cos(aAngle);
	float sin = std::sin(aAngle);
	return Mat44f{
		cos, -sin, 0.f, 0.f,
		sin, cos, 0.f, 0.f,
		0.f, 0.f, 1.f, 0.f,
		0.f, 0.f, 0.f, 1.f 
	}; // TODO: implement me
}

inline
Mat44f make_translation( Vec3f aTranslation ) noexcept
{
	return Mat44f{
		1.f, 0.f, 0.f, aTranslation.x,
		0.f, 1.f, 0.f, aTranslation.y,
		0.f, 0.f, 1.f, aTranslation.z,
		0.f, 0.f, 0.f, 1.f 
	}; // TODO: implement me
}
inline
Mat44f make_scaling( float aSX, float aSY, float aSZ ) noexcept
{
	return Mat44f{
		aSX, 0.f, 0.f, 0.f,
		0.f, aSY, 0.f, 0.f,
		0.f, 0.f, aSZ, 0.f,
		0.f, 0.f, 0.f, 1.f
	}; // TODO: implement me
}

inline
Mat44f make_perspective_projection( float aFovInRadians, float aAspect, float aNear, float aFar ) noexcept
{
	float s = 1 / (std::tan(aFovInRadians / 2));
	float sx = s / aAspect;
	float a = -((aFar + aNear) / (aFar - aNear));
	float b = -((2 * aFar * aNear) / (aFar - aNear));
	return Mat44f{
		sx , 0.f, 0.f, 0.f,
		0.f, s  , 0.f, 0.f,
		0.f, 0.f, a  , b  ,
		0.f, 0.f, -1.f, 0.f
	}; // TODO: implement me
}

inline
Mat33f mat44_to_mat33( Mat44f const& aM )
{

	return Mat33f{
		aM[0,0], aM[0,1], aM[0,2],
		aM[1,0], aM[1,1], aM[1,2],
		aM[2,0], aM[2,1], aM[2,2]
	}; // TODO: implement me
}

#endif // TRANSFORM3D_HPP_5737C400_DBBB_49FA_B38A_80BC455B1D68
