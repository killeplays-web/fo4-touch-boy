#pragma once
#include <cmath>
namespace PromptInput {
	// Bethesda BSButtonHint.NameToTextMap composite glyphs. Resolve only
	// pairs with an unambiguous geometric direction; centre is neutral.
	inline char Split(char glyph,float x,float y) {
		if(!std::isfinite(x)||!std::isfinite(y)||x<0||x>1||y<0||y>1) return 0;
		switch(glyph) {
			case 'J': case 'k': return x<0.45f?'I':x>0.55f?'N':0; // LT/RT
			case 'h': return x<0.45f?'G':x>0.55f?'L':0; // PS shoulders
			case 'q': return x<0.45f?'T':x>0.55f?'U':0; // D-pad L/R
			case 'r': return y<0.45f?'W':y>0.55f?'V':0; // D-pad U/D
			default:return glyph;
		}
	}
	inline int Stick(char glyph) {
		return glyph=='F'||glyph=='i'?1:glyph=='K'||glyph=='n'?2:0;
	}
}
