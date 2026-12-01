#pragma once
#include <cmath>

namespace ScreenProjection
{
	struct Point { float x, y; };
	// Invert a planar projective quad. Corners are TL, TR, BR, BL.
	inline bool Inverse(const Point (&q)[4], Point p, float& u, float& v)
	{
		const double dx1 = q[1].x-q[2].x, dx2 = q[3].x-q[2].x;
		const double dy1 = q[1].y-q[2].y, dy2 = q[3].y-q[2].y;
		const double sx = q[0].x-q[1].x+q[2].x-q[3].x;
		const double sy = q[0].y-q[1].y+q[2].y-q[3].y;
		const double d = dx1*dy2-dx2*dy1;
		if (std::abs(d)<1e-10) return false;
		const double g=(sx*dy2-dx2*sy)/d, h=(dx1*sy-sx*dy1)/d;
		const double a=q[1].x-q[0].x+g*q[1].x, b=q[3].x-q[0].x+h*q[3].x;
		const double c=q[0].x, e=q[1].y-q[0].y+g*q[1].y, f=q[3].y-q[0].y+h*q[3].y, k=q[0].y;
		const double A=a-p.x*g, B=b-p.x*h, C=e-p.y*g, D=f-p.y*h;
		const double det=A*D-B*C;
		if (std::abs(det)<1e-10) return false;
		u=static_cast<float>(((p.x-c)*D-B*(p.y-k))/det);
		v=static_cast<float>((A*(p.y-k)-(p.x-c)*C)/det);
		return std::isfinite(u) && std::isfinite(v) && 1+g*u+h*v>1e-8;
	}
}
