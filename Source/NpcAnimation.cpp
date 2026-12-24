#include "NpcAnimation.h"
#include "U7Globals.h"
#include "Geist/ResourceManager.h"

#include <string>

using namespace std;

namespace
{
	// Exult Actor::visible_frames — substitute when a pose frame is empty.
	constexpr int kVisibleFrames[16] = {
		0,  // standing
		0,  // step_right → standing
		0,  // step_left → standing
		0,  // ready → standing
		6,  // raise1 → strike1
		6,  // reach1 → strike1
		9,  // strike1 → strike2
		9,  // raise2 → strike2
		9,  // reach2 → strike2
		6,  // strike2 → strike1
		0,  // sit → standing
		0,  // bow → standing
		0,  // kneel → standing
		0,  // sleep → standing
		0,  // up → standing
		0,  // out → standing
	};

	bool HasShapeTexture(int shapenum, int frame)
	{
		// g_shapeTable is [1024][32] — only N (0–15) and S (16–31) blocks are loaded today.
		if (shapenum < 0 || shapenum >= 1024 || frame < 0 || frame >= 32)
			return false;
		return g_shapeTable[shapenum][frame].m_texture != nullptr;
	}

	Texture* ResolveShapeTexture(int shapenum, int facingBase, int poseNibble)
	{
		poseNibble &= 15;
		int frame = facingBase + poseNibble;
		if (HasShapeTexture(shapenum, frame))
			return &g_shapeTable[shapenum][frame].m_texture->m_Texture;

		const int altPose = NpcVisiblePoseFrame(poseNibble);
		frame = facingBase + altPose;
		if (HasShapeTexture(shapenum, frame))
			return &g_shapeTable[shapenum][frame].m_texture->m_Texture;

		// Last resort: standing in this facing, then standing north.
		if (HasShapeTexture(shapenum, facingBase + 0))
			return &g_shapeTable[shapenum][facingBase + 0].m_texture->m_Texture;
		if (HasShapeTexture(shapenum, 0))
			return &g_shapeTable[shapenum][0].m_texture->m_Texture;
		return nullptr;
	}

	Texture* GetFlippedTexture(int shapenum, int sourceFrame, const string& cacheName)
	{
		if (!HasShapeTexture(shapenum, sourceFrame))
			return nullptr;
		if (g_ResourceManager->DoesTextureExist(cacheName))
			return g_ResourceManager->GetTexture(cacheName);

		Image image = ImageCopy(g_shapeTable[shapenum][sourceFrame].m_texture->m_Image);
		ImageFlipHorizontal(&image);
		g_ResourceManager->AddTexture(image, cacheName);
		return g_ResourceManager->GetTexture(cacheName);
	}

	const vector<int>& PosesForAction(NpcAnimAction action)
	{
		static const vector<int> kWalk{ 0, 1, 0, 2, 0 };
		static const vector<int> kStand{ 0 };
		static const vector<int> kReady{ 3 };
		static const vector<int> kAttack1H{ 3, 4, 5, 6 };
		static const vector<int> kAttack2H{ 3, 7, 8, 9 };
		static const vector<int> kShoot{ 3, 11 };
		static const vector<int> kCast{ 11 };
		static const vector<int> kKneel{ 12 };
		static const vector<int> kSit{ 10 };
		static const vector<int> kSleep{ 13 };
		static const vector<int> kUp{ 14 };
		static const vector<int> kOut{ 15 };
		static const vector<int> kEmpty;
		switch (action)
		{
		case NpcAnimAction::Walk: return kWalk;
		case NpcAnimAction::Stand: return kStand;
		case NpcAnimAction::Ready: return kReady;
		case NpcAnimAction::Attack1H: return kAttack1H;
		case NpcAnimAction::Attack2H: return kAttack2H;
		case NpcAnimAction::Shoot: return kShoot;
		case NpcAnimAction::Cast: return kCast;
		case NpcAnimAction::Kneel: return kKneel;
		case NpcAnimAction::Sit: return kSit;
		case NpcAnimAction::Sleep: return kSleep;
		case NpcAnimAction::Up: return kUp;
		case NpcAnimAction::Out: return kOut;
		default: return kEmpty;
		}
	}

	// SW/W and SE/S read the south block. N/E and their mirrors read north.
	int FacingBaseForDir(int dir8)
	{
		dir8 = ((dir8 % 8) + 8) % 8;
		if (dir8 == 0 || dir8 == 1 || dir8 == 6 || dir8 == 7)
			return 16;
		return 0;
	}

	// Same fallback order as ResolveShapeTexture, so the tweak row matches the pixels.
	int SourceFrameForPose(int shapenum, int facingBase, int poseNibble)
	{
		poseNibble &= 15;
		int frame = facingBase + poseNibble;
		if (HasShapeTexture(shapenum, frame))
			return frame;

		frame = facingBase + NpcVisiblePoseFrame(poseNibble);
		if (HasShapeTexture(shapenum, frame))
			return frame;

		if (HasShapeTexture(shapenum, facingBase))
			return facingBase;
		if (HasShapeTexture(shapenum, 0))
			return 0;
		return -1;
	}

	// What the texture shows, for a weapon in the hand (SpriteFrameInfo).
	void RegisterFrame(Texture* tex, int shapenum, int frame, bool mirrored)
	{
		if (!tex || !HasShapeTexture(shapenum, frame))
			return;
		const ShapeData& sd = g_shapeTable[shapenum][frame];
		SpriteFrameInfo info;
		info.frame = frame;
		info.mirrored = mirrored;
		info.hotX = sd.m_xleft + 0.5f;
		info.hotY = sd.m_yabove + 0.5f;
		if (mirrored)
			info.hotX = static_cast<float>(tex->width) - info.hotX;
		RegisterSpriteFrameInfo(tex, info);
	}

	void AssignDirFromPoses(NpcActionTextures& out, NpcAnimAction action, int dir,
	                        int shapenum, int facingBase, const vector<int>& poses)
	{
		auto& clip = out.textures[static_cast<size_t>(action)][dir];
		clip.clear();
		clip.reserve(poses.size());
		for (int pose : poses)
		{
			Texture* tex = ResolveShapeTexture(shapenum, facingBase, pose);
			if (tex)
			{
				clip.push_back(tex);
				RegisterFrame(tex, shapenum, SourceFrameForPose(shapenum, facingBase, pose), false);
			}
		}
	}

	void AssignDirFlipped(NpcActionTextures& out, NpcAnimAction action, int dir,
	                      int shapenum, int sourceFacingBase, const vector<int>& poses,
	                      const char* label)
	{
		auto& clip = out.textures[static_cast<size_t>(action)][dir];
		clip.clear();
		clip.reserve(poses.size());
		for (size_t i = 0; i < poses.size(); ++i)
		{
			const int pose = poses[i] & 15;
			int srcFrame = sourceFacingBase + pose;
			if (!HasShapeTexture(shapenum, srcFrame))
				srcFrame = sourceFacingBase + NpcVisiblePoseFrame(pose);
			const string key = to_string(shapenum) + "_act_" + label + "_" +
				to_string(static_cast<int>(action)) + "_" + to_string(i);
			Texture* tex = GetFlippedTexture(shapenum, srcFrame, key);
			const bool flipped = tex != nullptr;
			if (!tex)
				tex = ResolveShapeTexture(shapenum, sourceFacingBase, pose);
			if (tex)
			{
				clip.push_back(tex);
				if (flipped)
					RegisterFrame(tex, shapenum, srcFrame, true);
			}
		}
	}

	void FillActionAllDirs(NpcActionTextures& out, NpcAnimAction action, int shapenum,
	                       const vector<int>& poses)
	{
		// NE ← North block; SW ← South block (matches current FillWalkTextures).
		// E/W blocks (32/48) are not in g_shapeTable[32] yet — mirror diagonals.
		AssignDirFromPoses(out, action, 4, shapenum, 0, poses);   // NE
		AssignDirFromPoses(out, action, 0, shapenum, 16, poses);  // SW

		AssignDirFlipped(out, action, 6, shapenum, 16, poses, "SE");
		AssignDirFlipped(out, action, 2, shapenum, 0, poses, "NW");

		out.textures[static_cast<size_t>(action)][1] =
			out.textures[static_cast<size_t>(action)][0]; // W ← SW
		out.textures[static_cast<size_t>(action)][5] =
			out.textures[static_cast<size_t>(action)][4]; // E ← NE
		out.textures[static_cast<size_t>(action)][3] =
			out.textures[static_cast<size_t>(action)][2]; // N ← NW
		out.textures[static_cast<size_t>(action)][7] =
			out.textures[static_cast<size_t>(action)][6]; // S ← SE
	}
}

int NpcVisiblePoseFrame(int poseNibble)
{
	poseNibble &= 15;
	return kVisibleFrames[poseNibble];
}

bool FillNpcActionTextures(NpcActionTextures& out, int shapenum)
{
	out = NpcActionTextures{};
	if (shapenum < 0 || shapenum >= 1024)
		return false;

	// Need at least north/south standing frames (same gate as FillWalkTextures).
	if (!HasShapeTexture(shapenum, 0) || !HasShapeTexture(shapenum, 16))
		return false;

	// One clip per action. Walk is the Exult cycle with stand between steps.
	for (int action = 0; action < static_cast<int>(NpcAnimAction::COUNT); ++action)
	{
		const NpcAnimAction anim = static_cast<NpcAnimAction>(action);
		FillActionAllDirs(out, anim, shapenum, PosesForAction(anim));
	}

	// Require walk NE/SW to have something drawable.
	if (out.textures[static_cast<size_t>(NpcAnimAction::Walk)][4].empty() ||
	    out.textures[static_cast<size_t>(NpcAnimAction::Walk)][0].empty())
		return false;

	out.valid = true;
	return true;
}

void CopyWalkTexturesFromActions(const NpcActionTextures& actions,
                                 std::vector<std::vector<Texture*>>& outWalk)
{
	outWalk.resize(8);
	const auto& walk = actions.textures[static_cast<size_t>(NpcAnimAction::Walk)];
	for (int d = 0; d < 8; ++d)
		outWalk[d] = walk[d];
}

Texture* GetNpcActionTexture(const NpcActionTextures& actions,
                               NpcAnimAction action, int dir8, int phase)
{
	if (!actions.valid)
		return nullptr;
	const size_t a = static_cast<size_t>(action);
	if (a >= static_cast<size_t>(NpcAnimAction::COUNT))
		return nullptr;
	dir8 = ((dir8 % 8) + 8) % 8;
	const auto& clip = actions.textures[a][dir8];
	if (clip.empty())
		return nullptr;
	if (phase < 0)
		phase = 0;
	return clip[static_cast<size_t>(phase) % clip.size()];
}

int GetNpcActionSourceFrame(int shapenum, NpcAnimAction action, int dir8, int phase)
{
	if (shapenum < 0 || shapenum >= 1024)
		return -1;
	const vector<int>& poses = PosesForAction(action);
	if (poses.empty())
		return -1;
	if (phase < 0)
		phase = 0;
	dir8 = ((dir8 % 8) + 8) % 8;
	const int base = FacingBaseForDir(dir8);
	const int pose = poses[static_cast<size_t>(phase) % poses.size()] & 15;
	return SourceFrameForPose(shapenum, base, pose);
}

int GetNpcActionPhaseCount(const NpcActionTextures& actions, NpcAnimAction action, int dir8)
{
	if (!actions.valid)
		return 0;
	const size_t a = static_cast<size_t>(action);
	if (a >= static_cast<size_t>(NpcAnimAction::COUNT))
		return 0;
	dir8 = ((dir8 % 8) + 8) % 8;
	return static_cast<int>(actions.textures[a][dir8].size());
}

const char* NpcAnimActionSheetSuffix(NpcAnimAction action)
{
	switch (action)
	{
	case NpcAnimAction::Stand: return "stand";
	case NpcAnimAction::Walk: return "";
	case NpcAnimAction::Ready: return "ready";
	case NpcAnimAction::Attack1H: return "attack1h";
	case NpcAnimAction::Attack2H: return "attack2h";
	case NpcAnimAction::Shoot: return "shoot";
	case NpcAnimAction::Cast: return "cast";
	case NpcAnimAction::Kneel: return "kneel";
	case NpcAnimAction::Sit: return "sit";
	case NpcAnimAction::Sleep: return "sleep";
	case NpcAnimAction::Up: return "up";
	case NpcAnimAction::Out: return "out";
	default: return "";
	}
}

void NpcPoseToAction(int poseNibble, NpcAnimAction& action, int& phase)
{
	action = NpcAnimAction::Stand;
	phase = 0;
	switch (poseNibble & 15)
	{
	case 0: action = NpcAnimAction::Stand; break;
	case 1: action = NpcAnimAction::Walk; phase = 1; break;
	case 2: action = NpcAnimAction::Walk; phase = 3; break;
	case 3: action = NpcAnimAction::Ready; break;
	case 4: action = NpcAnimAction::Attack1H; phase = 1; break; // raise1
	case 5: action = NpcAnimAction::Attack1H; phase = 2; break; // reach1
	case 6: action = NpcAnimAction::Attack1H; phase = 3; break; // strike1
	case 7: action = NpcAnimAction::Attack2H; phase = 1; break; // raise2
	case 8: action = NpcAnimAction::Attack2H; phase = 2; break; // reach2
	case 9: action = NpcAnimAction::Attack2H; phase = 3; break; // strike2
	case 10: action = NpcAnimAction::Sit; break;
	case 11: action = NpcAnimAction::Cast; break;               // bow
	case 12: action = NpcAnimAction::Kneel; break;
	case 13: action = NpcAnimAction::Sleep; break;
	case 14: action = NpcAnimAction::Up; break;
	case 15: action = NpcAnimAction::Out; break;
	default: break;
	}
}

Texture* GetNpcSheetTexture(const NpcActionTextures& sheets, NpcAnimAction action,
                            int dir8, int phase, int phaseCount)
{
	if (!sheets.valid)
		return nullptr;
	const size_t a = static_cast<size_t>(action);
	if (a >= static_cast<size_t>(NpcAnimAction::COUNT))
		return nullptr;
	dir8 = ((dir8 % 8) + 8) % 8;
	const auto& clip = sheets.textures[a][dir8];
	if (clip.empty())
		return nullptr;
	if (phase < 0)
		phase = 0;
	size_t column = static_cast<size_t>(phase);
	if (phaseCount > 0 && static_cast<int>(clip.size()) != phaseCount)
		column = static_cast<size_t>(phase) * clip.size() / static_cast<size_t>(phaseCount);
	return clip[column % clip.size()];
}

const char* NpcAnimActionName(NpcAnimAction action)
{
	switch (action)
	{
	case NpcAnimAction::Stand: return "Stand";
	case NpcAnimAction::Walk: return "Walk";
	case NpcAnimAction::Ready: return "Ready";
	case NpcAnimAction::Attack1H: return "Attack1H";
	case NpcAnimAction::Attack2H: return "Attack2H";
	case NpcAnimAction::Shoot: return "Shoot";
	case NpcAnimAction::Cast: return "Cast";
	case NpcAnimAction::Kneel: return "Kneel";
	case NpcAnimAction::Sit: return "Sit";
	case NpcAnimAction::Sleep: return "Sleep";
	case NpcAnimAction::Up: return "Up";
	case NpcAnimAction::Out: return "Out";
	default: return "Unknown";
	}
}
