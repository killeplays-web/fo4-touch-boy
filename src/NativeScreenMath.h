#pragma once
#include <cmath>

namespace NativeScreenMath
{
	// The two Bethesda getters expose texture-normalized hit coordinates
	// and a separate refraction correction. Only a real, finite image hit
	// may be forwarded to the movie.
	inline bool ImagePoint(float u,float v,float du,float dv,float w,float h,float& x,float& y)
	{
		u+=du;v+=dv;
		if(!std::isfinite(u)||!std::isfinite(v)||!std::isfinite(w)||!std::isfinite(h)||
			u<0||u>1||v<0||v>1||w<=0||h<=0) return false;
		x=u*w;y=v*h;
		return true;
	}

	// Convert image position through the actual movie viewport, not an
	// assumed aspect ratio or centered showAll frame.
	inline bool ViewportPoint(float x,float y,float w,float h,float bufferW,float bufferH,
		float left,float top,float viewportW,float viewportH,float& vx,float& vy)
	{
		if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(w)||!std::isfinite(h)||
			!std::isfinite(bufferW)||!std::isfinite(bufferH)||!std::isfinite(left)||!std::isfinite(top)||
			!std::isfinite(viewportW)||!std::isfinite(viewportH)||
			w<=0||h<=0||bufferW<=0||bufferH<=0||viewportW<=0||viewportH<=0) return false;
		vx=x/w*bufferW-left;vy=y/h*bufferH-top;
		return vx>=0&&vy>=0&&vx<=viewportW&&vy<=viewportH;
	}
}
