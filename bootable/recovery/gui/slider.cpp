/*
	Copyright 2017 TeamWin
	This file is part of TWRP/TeamWin Recovery Project.

	TWRP is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	TWRP is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with TWRP.  If not, see <http://www.gnu.org/licenses/>.
*/

// slider.cpp - GUISlider object
// Pulled & ported from https://raw.github.com/agrabren/RecoverWin/master/gui/slider.cpp

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>
#include "../data.hpp"

#include <string>

extern "C" {
#include "../twcommon.h"
}
#include "../minuitwrp/minui.h"

#include "rapidxml.hpp"
#include "objects.hpp"

GUISlider::GUISlider(xml_node<>* node) : GUIObject(node)
{
	xml_node<>* child;

	sAction = NULL;
	sSliderLabel = NULL;
	sSlider = NULL;
	sSliderUsed = NULL;
	sTouch = NULL;
	sTouchW = 20;
	sTouchH = 20; // default mirrors sTouchW; replaced below when a touch image loads

	if (!node)
	{
		LOGERR("GUISlider created without XML node\n");
		return;
	}

	// Load the resources
	child = FindNode(node, "resource");
	if (child)
	{
		sSlider = LoadAttrImage(child, "base");
		sSliderUsed = LoadAttrImage(child, "used");
		sTouch = LoadAttrImage(child, "touch");
	}

	// Load the text label
	sSliderLabel = new GUIText(node);
	if (sSliderLabel->Render() < 0)
	{
		delete sSliderLabel;
		sSliderLabel = NULL;
	}

	// Load the placement
	Placement TextPlacement = CENTER;
	LoadPlacement(FindNode(node, "placement"), &mRenderX, &mRenderY, &mRenderW, &mRenderH, &TextPlacement);

	if (sSlider && sSlider->GetResource()) {
		mRenderW = sSlider->GetWidth();
		mRenderH = sSlider->GetHeight();
	} else {
		mRenderW = mRenderH = 0;
	}
	if (TextPlacement == CENTER || TextPlacement == CENTER_X_ONLY) {
		mRenderX = mRenderX - (mRenderW / 2);
		if (TextPlacement == CENTER) {
			mRenderY = mRenderY - (mRenderH / 2);
		}
	}
	if (sSliderLabel) {
		int sTextX = mRenderX + (mRenderW / 2);
		int w, h;
		sSliderLabel->GetCurrentBounds(w, h);
		int sTextY = mRenderY + ((mRenderH - h) / 2);
		sSliderLabel->SetRenderPos(sTextX, sTextY);
		sSliderLabel->SetMaxWidth(mRenderW);
	}
	if (sTouch && sTouch->GetResource())
	{
		sTouchW = sTouch->GetWidth();  // Width of the "touch image" that follows the touch (arrow)
		sTouchH = sTouch->GetHeight(); // Height of the "touch image" that follows the touch (arrow)
	}

	//LOGINFO("mRenderW: %i mTouchW: %i\n", mRenderW, mTouchW);
	mActionX = mRenderX;
	mActionY = mRenderY;
	mActionW = mRenderW;
	mActionH = mRenderH;

	sAction = new GUIAction(node);

	sCurTouchX = mRenderX;
	sUpdate = 1;
	mDragging = false;
	mDragVelX = 0.0f;
	mDragN = 0;
}

GUISlider::~GUISlider()
{
	delete sAction;
	delete sSliderLabel;
}

int GUISlider::Render(void)
{
	if (!isConditionTrue())
		return 0;

	if (!sSlider || !sSlider->GetResource())
		return -1;

	// Draw the slider
	gr_blit(sSlider->GetResource(), 0, 0, mRenderW, mRenderH, mRenderX, mRenderY);

	// Draw the used
	if (sSliderUsed && sSliderUsed->GetResource() && sCurTouchX > mRenderX)
		gr_blit(sSliderUsed->GetResource(), 0, 0, sCurTouchX - mRenderX, mRenderH, mRenderX, mRenderY);

	// Draw the touch icon
	if (sTouch && sTouch->GetResource())
		gr_blit(sTouch->GetResource(), 0, 0, sTouchW, sTouchH, sCurTouchX, (mRenderY + ((mRenderH - sTouchH) / 2)));

	if (sSliderLabel) {
		int ret = sSliderLabel->Render();
		if (ret < 0)		return ret;
	}

	sUpdate = 0;
	return 0;
}

int GUISlider::Update(void)
{
	if (!isConditionTrue())
		return 0;

	if (sSliderLabel != NULL && sSliderLabel->Update() == 2)
		sUpdate = 1;

	if (sUpdate)
		return 2;
	return 0;
}

int GUISlider::NotifyVarChange(const std::string& varName, const std::string& value)
{
	GUIObject::NotifyVarChange(varName, value);

	if (sSliderLabel != NULL)
		sSliderLabel->NotifyVarChange(varName, value);
	return 0;
}

// Fling/slow-drag gesture tuning (owner spec 2026-12-25: "the bar has weight and
// you can fling it to slide, but if I deliberately slide slowly it should work").
#define SLIDER_GRAB_MARGIN   40    // px slack around the track so grabs need no pixel precision
#define SLIDER_FLING_DECAY_S 0.25f // seconds of exponential decay used to project fling travel
#define SLIDER_COMPLETE_PCT  85.0f // % of track travel that completes on release without a fling

static long long twSliderNowUs(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

int GUISlider::NotifyTouch(TOUCH_STATE state, int x, int y)
{
	if (!isConditionTrue())
		return -1;

	switch (state)
	{
	case TOUCH_START:
		// Grab zone = the full track plus a margin, so a slow grab anywhere along
		// the bar engages without pixel precision (Page-level hit-testing already
		// restricts delivery to this object's action region; the margin absorbs
		// finger radius at the edges). Knob-grab semantics unchanged: the knob
		// snaps so its center follows the finger, clamped to the track.
		if (x >= mRenderX - SLIDER_GRAB_MARGIN && x <= mRenderX + mRenderW + SLIDER_GRAB_MARGIN &&
			y >= mRenderY - SLIDER_GRAB_MARGIN && y <= mRenderY + mRenderH + SLIDER_GRAB_MARGIN)
		{
			sCurTouchX = x - (sTouchW / 2);
			if (sCurTouchX < mRenderX)
				sCurTouchX = mRenderX;
			if (sCurTouchX > mRenderX + mRenderW - sTouchW)
				sCurTouchX = mRenderX + mRenderW - sTouchW;
			mDragging = true;
			mDragVelX = 0.0f;
			mDragN = 0;
		}
		break;

	case TOUCH_DRAG:
	{
		if (!mDragging)
			return 0;

		// Generous vertical band around the track centerline: 2.5x the larger of
		// touch-icon height and bar height, floored at 30px. Fingers drift
		// vertically during swipes; outside the band the knob is FROZEN (x held),
		// never reset -- the old code cancelled the drag and snapped back to the
		// start on any drift, which is what made deliberate slides stall.
		int centerY = mRenderY + (mRenderH / 2);
		int base = (sTouchH > mRenderH) ? sTouchH : mRenderH;
		int band = (base * 5) / 2;
		if (band < 30)
			band = 30;
		if (y >= centerY - band && y <= centerY + band)
		{
			sCurTouchX = x - (sTouchW / 2);
			if (sCurTouchX < mRenderX)
				sCurTouchX = mRenderX;
			if (sCurTouchX > mRenderX + mRenderW - sTouchW)
				sCurTouchX = mRenderX + mRenderW - sTouchW;
		}

		// Sliding window of recent knob positions for the release fling estimate.
		long long now = twSliderNowUs();
		if (mDragN < kDragSamples)
		{
			mDragX[mDragN] = sCurTouchX;
			mDragTimeUs[mDragN] = now;
			mDragN++;
		}
		else
		{
			for (int i = 1; i < kDragSamples; i++)
			{
				mDragX[i - 1] = mDragX[i];
				mDragTimeUs[i - 1] = mDragTimeUs[i];
			}
			mDragX[kDragSamples - 1] = sCurTouchX;
			mDragTimeUs[kDragSamples - 1] = now;
		}
		if (mDragN > 0)
		{
			long long spanUs = mDragTimeUs[mDragN - 1] - mDragTimeUs[0];
			if (spanUs > 0)
				mDragVelX = float(mDragX[mDragN - 1] - mDragX[0]) * 1000000.0f / float(spanUs);
		}

		sUpdate = 1;
		break;
	}

	case TOUCH_RELEASE:
	{
		if (!mDragging)
			return 0;
		mDragging = false;

		// Completion semantics preserved: the classic end-of-track check still
		// fires the action. Added per owner spec -- a fast fling whose projected
		// decayed travel (velocity * decay time + current offset) crosses the end,
		// or a release already >= SLIDER_COMPLETE_PCT of the way, also completes:
		// the bar has weight. A paused/slow release mid-track does nothing and
		// the knob resets to the start, as before.
		int maxTravel = mRenderW - sTouchW;
		int travelled = sCurTouchX - mRenderX;
		float pct = (maxTravel > 0) ? (float(travelled) * 100.0f / float(maxTravel)) : 100.0f;
		bool completed = (travelled >= maxTravel) || (pct >= SLIDER_COMPLETE_PCT) ||
			((float)sCurTouchX + mDragVelX * SLIDER_FLING_DECAY_S) >= float(mRenderX + maxTravel);

		if (completed) {

#ifndef TW_NO_HAPTICS
			DataManager::Vibrate("tw_button_vibrate");
#endif

			sAction->doActions();
		}

		sCurTouchX = mRenderX;
		mDragVelX = 0.0f;
		mDragN = 0;
		sUpdate = 1;
		break;
	}

	case TOUCH_REPEAT:
	case TOUCH_HOLD:
		break;
	}
	return 0;
}
