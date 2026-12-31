#include "WeatherSystem.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "U7Player.h"
#include "Geist/Logging.h"
#include "Geist/SoundSystem.h"
#include "Geist/Engine.h"
#include "Geist/Config.h"
#include "Geist/Globals.h"
#include "Geist/ScriptingSystem.h"
#include "rlgl.h"
#include "raymath.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <array>
#include <fstream>
#include <string>
#include <unordered_set>

std::unique_ptr<WeatherSystem> g_WeatherSystem;

namespace
{
	// The canvas the weather is drawn on: 640x360, wider or taller on other screen shapes.
	int CanvasWidth()
	{
		return g_Engine && g_Engine->m_RenderWidth > 0.0f ? static_cast<int>(g_Engine->m_RenderWidth) : 640;
	}

	int CanvasHeight()
	{
		return g_Engine && g_Engine->m_RenderHeight > 0.0f ? static_cast<int>(g_Engine->m_RenderHeight) : 360;
	}

	// Its size compared with 640x360.
	float CanvasArea()
	{
		return CanvasWidth() * CanvasHeight() / (640.0f * 360.0f);
	}

	constexpr float kFlashDuration = 0.12f;
	// Daylight multiply at full overcast fade (1 = no dim). Lower = darker.
	// Was a flat 0.42 (~58% darker) — too heavy for light rain; now intensity-scaled and lighter overall.
	constexpr int kOvercastVeilAlpha = 55; // was 70; intensity scale applied on top
	constexpr float kFogDimR = 0.55f;
	constexpr float kFogDimG = 0.60f;
	constexpr float kFogDimB = 0.68f;
	constexpr int kFogVeilAlpha = 150;

	float FogIntensityScale(WeatherIntensity intensity)
	{
		switch (intensity)
		{
		case WeatherIntensity::Light:  return 0.55f;
		case WeatherIntensity::Heavy:  return 1.35f;
		case WeatherIntensity::Medium:
		default:                       return 1.0f;
		}
	}

	// Lighting multiply at full fade: Light drizzle barely dims; keep Heavy shy of old 0.42.
	float OvercastDimMultiplier(WeatherIntensity intensity)
	{
		switch (intensity)
		{
		case WeatherIntensity::Light:  return 0.90f; // ~10% darker
		case WeatherIntensity::Heavy:  return 0.70f; // ~30% darker (was 0.55 / flat 0.42)
		case WeatherIntensity::Medium:
		default:                       return 0.80f; // ~20% darker
		}
	}

	Color LerpSkyColor(Color a, Color b, float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return Color{
			static_cast<unsigned char>(a.r + (b.r - a.r) * t),
			static_cast<unsigned char>(a.g + (b.g - a.g) * t),
			static_cast<unsigned char>(a.b + (b.b - a.b) * t),
			static_cast<unsigned char>(a.a + (b.a - a.a) * t)
		};
	}

	Color ScaleSkyColor(Color c, float mul)
	{
		mul = std::clamp(mul, 0.0f, 1.5f);
		return Color{
			static_cast<unsigned char>(std::clamp(static_cast<int>(c.r * mul), 0, 255)),
			static_cast<unsigned char>(std::clamp(static_cast<int>(c.g * mul), 0, 255)),
			static_cast<unsigned char>(std::clamp(static_cast<int>(c.b * mul), 0, 255)),
			c.a
		};
	}

	float OvercastVeilScale(WeatherIntensity intensity)
	{
		switch (intensity)
		{
		case WeatherIntensity::Light:  return 0.40f;
		case WeatherIntensity::Heavy:  return 0.95f;
		case WeatherIntensity::Medium:
		default:                       return 0.65f;
		}
	}

	// Continuous wind uses WindUnitWX/WZ: 0° = N (-Z), wx=sin(yaw), wz=-cos(yaw).

	constexpr float kSkyCloudFadeInSec = 3.0f;

	// Weather 10 celestial constants
	// 10.4 lunar continuity (±12h trails); 10.5 seasonal sun peak (Jan=spring equinox, U7R convention).
	// Fixed civil dawn/dusk in 10.5; SeasonalSunrise/SunsetHour stubs for Weather 14.
	constexpr float kCelestialRadius = 110.0f; // just inside dome (120)
	constexpr float kSiderealDegPerHour = 15.0f;
	constexpr float kMonthlyStarDriftDeg = 2.5f;
	constexpr float kCelestialPoleTiltDeg = 55.0f; // angle from zenith → mid-latitude rise/set
	// Dome skirt fills sky below world-horizontal (draw only). Celestial lip is el=0.
	constexpr float kSkySkirtDeg = 22.0f;
	constexpr int kStarCount = 220;
	constexpr float kConstellationPrincipalBrightness = 0.75f;
	constexpr float kProceduralRejectSepDeg = 1.5f;
	constexpr const char* kConstellationSchema = "u7r.constellation.v1";
	constexpr const char* kConstellationDir = "Data/Constellations";
	constexpr float kWorldHorizonDeg = 0.0f;
	// Golden hour / amber: 4° → 0° at dusk/dawn lips; linear warmth.
	constexpr float kSunGoldenElDeg = 4.0f;
	constexpr float kSunWarmthElDeg = kSunGoldenElDeg;
	constexpr float kMoonWarmthElDeg = 15.0f;
	constexpr float kPlanetRadius = .44f;
	constexpr float kSunDiscRadius = 3.6f;
	constexpr float kSunCoronaRadius = 9.0f; // soft radial falloff (replaces hard halo disc)
	constexpr float kSunAngularRadiusDeg = (kSunDiscRadius / kCelestialRadius) * (180.0f / PI);
	// Equinox baseline peak; Weather 10.5 seasons swing ±10° via SeasonalSunPeakElDegAt.
	constexpr float kSunPeakElDeg = 68.0f;
	constexpr float kSunPeakElSeasonAmpDeg = 10.0f;
	constexpr double kBritannianYearDays = 336.0;
	// U7R artistic convention (not Black Gate lore): day 0 = spring equinox; summer max at 84.
	constexpr double kSeasonalSummerDayIndex = 84.0;
	constexpr float kSunCulminationHour = 0.5f * (kDawnEndHour + kDuskStartHour); // 13:30
	// Geometric rise/set (el=0); rate 12°/h from golden lips at 7:00 / 20:00.
	constexpr float kDuskSunSetHour =
		kDuskStartHour + kSunGoldenElDeg / kSunTwilightElRateDegPerHour; // ~20:20
	constexpr float kDawnSunRiseHour =
		kDawnEndHour - kSunGoldenElDeg / kSunTwilightElRateDegPerHour;   // ~6:40
	constexpr float kSunAzRateDegPerHour = 10.0f;
	constexpr float kSunDayAz0 = 115.0f; // 7:00 golden (legacy span identity)
	constexpr float kSunDayAz1 = 245.0f; // 20:00 golden
	// Rise/set az from prior schedule so E→W span matches approved Britannia identity.
	constexpr float kSunRiseAzDeg =
		kSunDayAz0 - kSunAzRateDegPerHour * (kDawnEndHour - kDawnSunRiseHour);
	constexpr float kSunSetAzDeg =
		kSunDayAz1 + kSunAzRateDegPerHour * (kDuskSunSetHour - kDuskStartHour);
	constexpr float kSunPeakAzDeg = 0.5f * (kSunRiseAzDeg + kSunSetAzDeg); // ~180°
	// Pre-dawn / post-set skirts (still on day circle; night Hermite outside).
	constexpr float kDawnSkirtStartHour =
		kDawnSunRiseHour - (kSkySkirtDeg / kSunTwilightElRateDegPerHour);
	constexpr float kDuskSkirtEndHour =
		kDuskSunSetHour + (kSkySkirtDeg / kSunTwilightElRateDegPerHour);
	constexpr float kMoonGlowRadiusScale = 2.6f;
	constexpr float kShootingStarDefaultMeanSeconds = 90.0f; // real-time mean gap between spawns
	// Modelo A moons: calendar owns phase; geometry places vs sun with personality offsets.
	constexpr float kTrammelAzBiasDeg = 14.0f;
	constexpr float kFeluccaAzBiasDeg = -18.0f;
	constexpr float kTrammelInclPersonalityDeg = 10.0f;
	constexpr float kFeluccaInclPersonalityDeg = -12.0f;
	constexpr float kTrammelMoonRadius = 3.2f;
	constexpr float kFeluccaMoonRadius = 2.1f;
	constexpr float kMoonAltitudeVisDeg = 8.0f; // softstep 0→1 above geometric horizon
	constexpr float kTrammelLightWeight = 0.70f;
	constexpr float kFeluccaLightWeight = 0.65f * 0.45f; // preserve prior combined weight
	constexpr float kSkyLumNight = 0.08f;
	constexpr float kSkyLumDay = 1.0f;
	constexpr float kContrastSoft = 0.22f;

	// Orrery offsets[state 0..9][planet frame 0..7] = {dx, dy} tiles (Kitrinx UC_SetOrrery / B0).
	// S0 = retail start (spread); S9 = all nine plot flags set (cluster). Sky refs only; mesa later.
	constexpr short kOrreryOffsets[10][8][2] = {
		/* S0 */ {{2, -3}, {3, -3}, {1, -6}, {6, -2}, {7, -1}, {8, 1}, {-4, 8}, {9, -2}},
		/* S1 */ {{3, -1}, {4, -1}, {-5, -3}, {3, 6}, {7, 2}, {4, 7}, {-8, 4}, {8, 5}},
		/* S2 */ {{3, 1}, {3, 2}, {-3, 4}, {-5, 4}, {2, 7}, {-2, 8}, {-9, 1}, {2, 9}},
		/* S3 */ {{1, 3}, {1, 4}, {4, 3}, {-5, -3}, {-4, 6}, {-7, 4}, {-9, -1}, {-4, 9}},
		/* S4 */ {{-2, 3}, {-2, 4}, {5, -2}, {5, -4}, {-7, 2}, {-8, 1}, {-8, -4}, {-8, 6}},
		/* S5 */ {{-4, 1}, {-5, 1}, {-5, -3}, {6, 3}, {-7, -2}, {-7, -4}, {-7, -6}, {-10, 1}},
		/* S6 */ {{-4, -1}, {-5, -1}, {-3, 4}, {-3, 6}, {-6, -4}, {-5, -6}, {-7, -6}, {-10, -2}},
		/* S7 */ {{-4, -2}, {-4, -3}, {4, 3}, {-6, 1}, {-5, -5}, {-3, -7}, {-4, -8}, {-8, -6}},
		/* S8 */ {{-3, -3}, {-3, -4}, {5, -2}, {-3, -5}, {-1, -7}, {0, -8}, {-1, -9}, {-5, -9}},
		/* S9 */ {{0, -4}, {0, -5}, {1, -6}, {1, -6}, {1, -7}, {1, -8}, {1, -9}, {-1, -10}}
	};

	constexpr Color kPlanetColors[8] = {
		{180, 200, 255, 255}, // Honesty-ish pale blue
		{120, 180, 255, 255},
		{220, 140, 90, 255},
		{200, 80, 70, 255},
		{90, 200, 110, 255},
		{200, 160, 60, 255},  // ringed / honor warm
		{160, 100, 200, 255},
		{210, 210, 220, 255}
	};

	// Weather 10.2 B — narrative-anchored apparent orbits (not Kepler / not Black Gate).
	// Amp shrinks toward S9 (table cluster); full sun+moon AA is a later narrative beat.
	constexpr float kPlanetEclipticDecDeg = 0.0f;
	constexpr float kPlanetInclDeg[8] = {
		-2.4f, -1.7f, -0.9f, -0.3f, 0.3f, 0.9f, 1.7f, 2.4f
	}; // identity Dec bias |incl| ≤ 3°
	constexpr float kPlanetMeanMotion[8] = {
		0.11f, 0.13f, 0.09f, 0.15f, 0.08f, 0.12f, 0.10f, 0.14f
	}; // cycles per Britannia day
	constexpr float kPlanetPhase0[8] = {
		0.00f, 0.12f, 0.31f, 0.47f, 0.58f, 0.71f, 0.83f, 0.94f
	};
	constexpr float kPlanetNodeRad[8] = {
		0.0f, 0.7f, 1.4f, 2.1f, 2.8f, 3.5f, 4.2f, 5.0f
	};
	constexpr float kPlanetLatScale[8] = {
		0.55f, 0.70f, 0.40f, 0.80f, 0.50f, 0.65f, 0.45f, 0.75f
	};
	constexpr float kPlanetAmpS0Deg = 15.0f; // mid of ~12–18°
	constexpr float kPlanetAmpS9Deg = 3.0f;  // mid of ~2–4°

	// Felucca phase index 0..7 per day-of-month 1..28 (Codex / U5 table).
	constexpr int kFeluccaPhaseByDay[28] = {
		0, 1, 1, 2, 2, 3, 3, 4, 5, 5, 6, 6, 7, 7,
		0, 1, 1, 2, 2, 3, 3, 4, 5, 5, 6, 6, 7, 7
	};

	float DegToRad(float deg) { return deg * (PI / 180.0f); }
	float RadToDeg(float rad) { return rad * (180.0f / PI); }

	// Same ramp as DrawSkyHemisphere stacks: t=0 at skirt bottom, t=1 at zenith.
	Color SkyGradientColorAtStackT(Color zenith, Color mid, Color horizon, float t)
	{
		const float skirtRad = DegToRad(kSkySkirtDeg);
		const float latSpan = (PI * 0.5f) - (-skirtRad);
		const float tEquator = skirtRad / latSpan;
		t = std::clamp(t, 0.0f, 1.0f);
		if (t <= tEquator)
		{
			return horizon;
		}
		const float u = (t - tEquator) / std::max(1.0e-4f, 1.0f - tEquator);
		if (u <= 0.5f)
		{
			return LerpSkyColor(horizon, mid, u * 2.0f);
		}
		return LerpSkyColor(mid, zenith, (u - 0.5f) * 2.0f);
	}

	Color SkyGradientColorAtElevationDeg(Color zenith, Color mid, Color horizon, float elevationDeg)
	{
		const float skirtRad = DegToRad(kSkySkirtDeg);
		const float latMin = -skirtRad;
		const float latSpan = (PI * 0.5f) - latMin;
		const float t = (DegToRad(elevationDeg) - latMin) / latSpan;
		return SkyGradientColorAtStackT(zenith, mid, horizon, t);
	}

	float Smoothstep(float edge0, float edge1, float x)
	{
		if (edge1 <= edge0)
		{
			return x >= edge1 ? 1.0f : 0.0f;
		}
		const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	float SiderealYawDeg()
	{
		// Continuous seasonal drift via official g_britannianDayIndex (no month-step jumps).
		const double hours = static_cast<double>(GetSmoothClockHours());
		const double totalDays =
			static_cast<double>(g_britannianDayIndex) + hours / 24.0;
		const double yaw =
			hours * static_cast<double>(kSiderealDegPerHour)
			+ totalDays * (static_cast<double>(kMonthlyStarDriftDeg) / 28.0);
		return static_cast<float>(std::fmod(yaw, 360.0));
	}

	int TrammelPhaseIndexForDay(int day1to28)
	{
		const int day = std::clamp(day1to28, 1, 28);
		return std::max(0, (day + 8) % 9 - 1); // 0..7
	}

	int FeluccaPhaseIndexForDay(int day1to28)
	{
		const int day = std::clamp(day1to28, 1, 28);
		return kFeluccaPhaseByDay[day - 1];
	}

	int TrammelPhaseIndex()
	{
		return TrammelPhaseIndexForDay(static_cast<int>(std::max(1u, g_dayOfMonth)));
	}

	int FeluccaPhaseIndex()
	{
		return FeluccaPhaseIndexForDay(static_cast<int>(std::clamp(g_dayOfMonth, 1u, 28u)));
	}

	void NextBritannianCalendarDay(unsigned int month, unsigned int day,
		unsigned int& outMonth, unsigned int& outDay)
	{
		outMonth = std::clamp(month, 1u, 12u);
		outDay = std::clamp(day, 1u, 28u) + 1u;
		if (outDay > 28u)
		{
			outDay = 1u;
			++outMonth;
			if (outMonth > 12u)
			{
				outMonth = 1u;
			}
		}
	}

	float NormalizeDeg360(float deg)
	{
		deg = std::fmod(deg, 360.0f);
		if (deg < 0.0f)
		{
			deg += 360.0f;
		}
		return deg;
	}

	// Azimuth matching SkyDirFromAzEl: 0=+Z (N), 90=+X (E).
	float AzimuthDegFromDir(Vector3 dir)
	{
		const float flatSq = dir.x * dir.x + dir.z * dir.z;
		if (flatSq < 1.0e-8f)
		{
			return 0.0f;
		}
		return NormalizeDeg360(RadToDeg(std::atan2(dir.x, dir.z)));
	}

	float ShortestAzDeltaDeg(float a0, float a1)
	{
		float d = NormalizeDeg360(a1) - NormalizeDeg360(a0);
		if (d > 180.0f)
		{
			d -= 360.0f;
		}
		else if (d < -180.0f)
		{
			d += 360.0f;
		}
		return d;
	}

	// Warm band vs view elevation: continuous through el=0 and −22° skirt.
	float WarmHorizonWeight(float viewElDeg)
	{
		// Knots: −22 → 0.35, 0 → 1, +15 → 0.45, +45 → 0.
		if (viewElDeg <= -kSkySkirtDeg)
		{
			return 0.35f;
		}
		if (viewElDeg < 0.0f)
		{
			const float t = (viewElDeg - (-kSkySkirtDeg)) / kSkySkirtDeg;
			return 0.35f + (1.0f - 0.35f) * std::clamp(t, 0.0f, 1.0f);
		}
		if (viewElDeg < 15.0f)
		{
			const float t = viewElDeg / 15.0f;
			return 1.0f + (0.45f - 1.0f) * std::clamp(t, 0.0f, 1.0f);
		}
		if (viewElDeg < 45.0f)
		{
			const float t = (viewElDeg - 15.0f) / 30.0f;
			return 0.45f * (1.0f - std::clamp(t, 0.0f, 1.0f));
		}
		return 0.0f;
	}

	// Sun elevation twilight window ≈ [−10°, +8°], peak near 0°.
	float WarmSolarWeight(float sunElDeg)
	{
		if (sunElDeg <= -10.0f || sunElDeg >= 8.0f)
		{
			return 0.0f;
		}
		if (sunElDeg < 0.0f)
		{
			return Smoothstep(-10.0f, 0.0f, sunElDeg);
		}
		return 1.0f - Smoothstep(0.0f, 8.0f, sunElDeg);
	}

	// Cubic Hermite: p(0)=p0, p(1)=p1, p'(0)=m0, p'(1)=m1 (derivatives wrt t).
	float Hermite1D(float t, float p0, float p1, float m0, float m1)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		const float t2 = t * t;
		const float t3 = t2 * t;
		return (2.0f * t3 - 3.0f * t2 + 1.0f) * p0
			+ (t3 - 2.0f * t2 + t) * m0
			+ (-2.0f * t3 + 3.0f * t2) * p1
			+ (t3 - t2) * m1;
	}

	// d/dt of Hermite1D (same basis).
	float Hermite1DDeriv(float t, float p0, float p1, float m0, float m1)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		const float t2 = t * t;
		return (6.0f * t2 - 6.0f * t) * p0
			+ (3.0f * t2 - 4.0f * t + 1.0f) * m0
			+ (-6.0f * t2 + 6.0f * t) * p1
			+ (3.0f * t2 - 2.0f * t) * m1;
	}

	// Keep overnight Hermite increasing: clamp endpoint slopes into (0, 3Δ] (Fritsch-style).
	void LimitMonotoneHermiteTangents(float p0, float p1, float& m0, float& m1)
	{
		const float delta = p1 - p0;
		if (delta <= 1.0e-6f)
		{
			m0 = 0.0f;
			m1 = 0.0f;
			return;
		}
		const float maxM = 3.0f * delta;
		if (m0 < 0.0f)
		{
			m0 = 0.0f;
		}
		if (m1 < 0.0f)
		{
			m1 = 0.0f;
		}
		if (m0 > maxM)
		{
			m0 = maxM;
		}
		if (m1 > maxM)
		{
			m1 = maxM;
		}
	}

	// Calendar phase 0..7 → full-cycle angle 0..315° (not astronomical elongation 0..180).
	float PhaseCycleAngleDeg(int phase0to7)
	{
		return static_cast<float>(std::clamp(phase0to7, 0, 7)) * 45.0f;
	}

	float LerpAngleCircularDeg(float a0, float a1, float t)
	{
		a0 = NormalizeDeg360(a0);
		a1 = NormalizeDeg360(a1);
		float delta = a1 - a0;
		if (delta > 180.0f)
		{
			delta -= 360.0f;
		}
		else if (delta < -180.0f)
		{
			delta += 360.0f;
		}
		return NormalizeDeg360(a0 + delta * std::clamp(t, 0.0f, 1.0f));
	}

	// 0 = new … 1 = full from cycle angle (cos-symmetric about full).
	float IlluminationFromCycleAngleDeg(float cycleAngleDeg)
	{
		const float c = std::cos(DegToRad(cycleAngleDeg));
		return std::clamp(0.5f * (1.0f - c), 0.0f, 1.0f);
	}

	float PhaseIllumination(int phase0to7)
	{
		return IlluminationFromCycleAngleDeg(PhaseCycleAngleDeg(phase0to7));
	}

	// Smooth cycle angle between sample day's and next day's table indices (incl. 28→1).
	float SmoothPhaseCycleAngleDegAt(bool trammel, unsigned int month, unsigned int day, float hourInDay)
	{
		month = std::clamp(month, 1u, 12u);
		day = std::clamp(day, 1u, 28u);
		float h = hourInDay;
		while (h >= 24.0f)
		{
			h -= 24.0f;
			NextBritannianCalendarDay(month, day, month, day);
		}
		while (h < 0.0f)
		{
			h += 24.0f;
			// Step backward one Britannian day (28-day months).
			if (day <= 1u)
			{
				day = 28u;
				month = (month <= 1u) ? 12u : (month - 1u);
			}
			else
			{
				--day;
			}
		}

		unsigned int nextMonth = month;
		unsigned int nextDay = day;
		NextBritannianCalendarDay(month, day, nextMonth, nextDay);

		const int i0 = trammel ? TrammelPhaseIndexForDay(static_cast<int>(day))
			: FeluccaPhaseIndexForDay(static_cast<int>(day));
		const int i1 = trammel ? TrammelPhaseIndexForDay(static_cast<int>(nextDay))
			: FeluccaPhaseIndexForDay(static_cast<int>(nextDay));

		const float fracDay = std::clamp(h / 24.0f, 0.0f, 1.0f);
		return LerpAngleCircularDeg(PhaseCycleAngleDeg(i0), PhaseCycleAngleDeg(i1), fracDay);
	}

	float SmoothPhaseCycleAngleDeg(bool trammel)
	{
		return SmoothPhaseCycleAngleDegAt(
			trammel, g_month, g_dayOfMonth, GetSmoothClockHours());
	}

	// Normalize hour into [0,24) advancing month/day (for trail samples across midnight / 28→1).
	void NormalizeSampleCivilTime(unsigned int& month, unsigned int& day, float& hourInDay)
	{
		month = std::clamp(month, 1u, 12u);
		day = std::clamp(day, 1u, 28u);
		while (hourInDay >= 24.0f)
		{
			hourInDay -= 24.0f;
			NextBritannianCalendarDay(month, day, month, day);
		}
		while (hourInDay < 0.0f)
		{
			hourInDay += 24.0f;
			if (day <= 1u)
			{
				day = 28u;
				month = (month <= 1u) ? 12u : (month - 1u);
			}
			else
			{
				--day;
			}
		}
	}

	// SplitMix-ish — breaks sequential cord patterns better than a single multiply.
	float Hash01(int n)
	{
		std::uint32_t x = static_cast<std::uint32_t>(n) * 0x9E3779B9u;
		x ^= x >> 16;
		x *= 0x85EBCA6Bu;
		x ^= x >> 13;
		x *= 0xC2B2AE35u;
		x ^= x >> 16;
		return static_cast<float>(x & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
	}

	float Hash01(int a, int b)
	{
		return Hash01(a * 73856093 ^ b * 19349663);
	}

	struct SunDayCircle;
	void SunAzElFromClock(float clockHours, const SunDayCircle& sc, float& outAz, float& outEl);
	// Day-circle sun for moon placement (extrapolates through night; no Hermite S).
	Vector3 SunDirForMoonPlacement(float clockHours, const SunDayCircle& sc);
	Vector3 EquatorialDir(float raDeg, float decDeg);
	Vector3 RotateCelestial(Vector3 restDir, float siderealDeg);
	Vector3 CelestialPoleAxis();
	Vector3 RotateAroundAxis(Vector3 v, Vector3 axis, float angleRad);
	float ElevationDegFromDir(Vector3 dir);
	float PlanetAmpDegForState(int state);
	Vector3 PlanetRefRestDir(int state, int frame);
	Vector3 LocalInclinedOrbitalMotion(Vector3 refDir, int frame, double tDays, float ampDeg);
	Vector3 PlanetRestDir(int state, int frame);
	Vector3 PlanetSkyDir(int state, int frame, float siderealDeg);
	float OrreryAnimEase(float u);
	Vector3 UnitSlerp(Vector3 a, Vector3 b, float t);

	struct MoonState
	{
		Vector3 dir{ 0.0f, 1.0f, 0.0f };
		float elevationDeg = 0.0f;
		float cycleAngleDeg = 0.0f;
		float illumination = 0.0f;
		float altitudeVis = 0.0f; // 0 below geometric horizon → 1 above soft band
		float radius = 2.0f;
	};

	float MoonAltitudeVis(float elevationDeg)
	{
		return Smoothstep(0.0f, kMoonAltitudeVisDeg, elevationDeg);
	}

	// Place moon vs sun: separation matches illum; sign from waxing/waning; personality bias/incl.
	// Weather 10.4 C: inclination via small rotation (keeps unit arc), not pole-add+renorm (that kinked paths).
	// Weather 10.4 closeout: callers must pass day-circle sun (SunDirForMoonPlacement), not night Hermite.
	Vector3 PlaceMoonDirVsSun(Vector3 sunDir, float cycleAngleDeg, float azBiasDeg, float inclPersonalityDeg)
	{
		const float illum = IlluminationFromCycleAngleDeg(cycleAngleDeg);
		const float sepDeg = RadToDeg(std::acos(std::clamp(1.0f - 2.0f * illum, -1.0f, 1.0f)));
		const float cycle = NormalizeDeg360(cycleAngleDeg);
		const float signedSep = ((cycle <= 180.0f) ? sepDeg : -sepDeg) + azBiasDeg;

		const Vector3 pole = CelestialPoleAxis();
		Vector3 dir = Vector3Normalize(RotateAroundAxis(sunDir, pole, DegToRad(signedSep)));
		Vector3 east = Vector3CrossProduct(pole, dir);
		if (Vector3LengthSqr(east) > 1.0e-8f)
		{
			east = Vector3Normalize(east);
			dir = Vector3Normalize(RotateAroundAxis(dir, east, DegToRad(inclPersonalityDeg)));
		}
		return dir;
	}

	void EvaluateMoon(bool trammel, Vector3 sunDir, MoonState& out,
		unsigned int month, unsigned int day, float hourInDay)
	{
		out.cycleAngleDeg = SmoothPhaseCycleAngleDegAt(trammel, month, day, hourInDay);
		out.illumination = IlluminationFromCycleAngleDeg(out.cycleAngleDeg);
		out.radius = trammel ? kTrammelMoonRadius : kFeluccaMoonRadius;
		out.dir = PlaceMoonDirVsSun(
			sunDir,
			out.cycleAngleDeg,
			trammel ? kTrammelAzBiasDeg : kFeluccaAzBiasDeg,
			trammel ? kTrammelInclPersonalityDeg : kFeluccaInclPersonalityDeg);
		out.elevationDeg = ElevationDegFromDir(out.dir);
		out.altitudeVis = MoonAltitudeVis(out.elevationDeg);
	}

	void EvaluateMoon(bool trammel, Vector3 sunDir, MoonState& out)
	{
		EvaluateMoon(trammel, sunDir, out, g_month, g_dayOfMonth, GetSmoothClockHours());
	}

	void EvaluateMoons(Vector3 sunDir, MoonState& outTrammel, MoonState& outFelucca,
		unsigned int month, unsigned int day, float hourInDay)
	{
		EvaluateMoon(true, sunDir, outTrammel, month, day, hourInDay);
		EvaluateMoon(false, sunDir, outFelucca, month, day, hourInDay);
	}

	void EvaluateMoons(Vector3 sunDir, MoonState& outTrammel, MoonState& outFelucca)
	{
		EvaluateMoons(sunDir, outTrammel, outFelucca, g_month, g_dayOfMonth, GetSmoothClockHours());
	}

	float DirAngleDeg(Vector3 a, Vector3 b)
	{
		const float d = Vector3DotProduct(Vector3Normalize(a), Vector3Normalize(b));
		return RadToDeg(std::acos(std::clamp(d, -1.0f, 1.0f)));
	}

	float SkyLuminance(float dayAmount)
	{
		return kSkyLumNight + (kSkyLumDay - kSkyLumNight) * std::clamp(dayAmount, 0.0f, 1.0f);
	}

	// Intrinsic body luminance vs sky → visibility (body does not lose power; sky washes it out).
	float BodyContrastVis(float bodyIntrinsicLum, float skyLum)
	{
		bodyIntrinsicLum = std::clamp(bodyIntrinsicLum, 0.0f, 1.5f);
		return Smoothstep(skyLum, skyLum + kContrastSoft, bodyIntrinsicLum);
	}

	// Rest-frame direction: az 0=+Z (N), 90=+X (E); el -90..+90.
	Vector3 SkyDirFromAzEl(float azDeg, float elDeg)
	{
		const float el = DegToRad(std::clamp(elDeg, -89.0f, 89.0f));
		const float az = DegToRad(azDeg);
		const float cosEl = std::cos(el);
		return Vector3Normalize(Vector3{
			cosEl * std::sin(az),
			std::sin(el),
			cosEl * std::cos(az)
		});
	}

	Vector3 CelestialPoleAxis()
	{
		const float tilt = DegToRad(kCelestialPoleTiltDeg);
		return Vector3Normalize(Vector3{ 0.0f, std::cos(tilt), std::sin(tilt) });
	}

	Vector3 RotateAroundAxis(Vector3 v, Vector3 axis, float angleRad)
	{
		const float c = std::cos(angleRad);
		const float s = std::sin(angleRad);
		const Vector3 axisN = Vector3Normalize(axis);
		const float d = Vector3DotProduct(axisN, v);
		return Vector3Add(
			Vector3Add(Vector3Scale(v, c), Vector3Scale(Vector3CrossProduct(axisN, v), s)),
			Vector3Scale(axisN, d * (1.0f - c)));
	}

	Vector3 RotateCelestial(Vector3 restDir, float siderealDeg)
	{
		return Vector3Normalize(RotateAroundAxis(restDir, CelestialPoleAxis(), DegToRad(siderealDeg)));
	}

	float ElevationDegFromDir(Vector3 dir)
	{
		return RadToDeg(std::asin(std::clamp(dir.y, -1.0f, 1.0f)));
	}

	Vector3 SkyWorldPosFromDir(Camera camera, Vector3 dir)
	{
		return Vector3Add(camera.position, Vector3Scale(Vector3Normalize(dir), kCelestialRadius));
	}

	bool BillboardBasis(Camera camera, Vector3 worldPos, Vector3& outRight, Vector3& outUp)
	{
		Vector3 toCam = Vector3Subtract(camera.position, worldPos);
		if (Vector3LengthSqr(toCam) < 0.0001f)
		{
			return false;
		}
		toCam = Vector3Normalize(toCam);
		Vector3 right = Vector3CrossProduct(camera.up, toCam);
		if (Vector3LengthSqr(right) < 0.0001f)
		{
			right = Vector3CrossProduct(Vector3{ 0, 0, 1 }, toCam);
		}
		if (Vector3LengthSqr(right) < 0.0001f)
		{
			return false;
		}
		outRight = Vector3Normalize(right);
		outUp = Vector3Normalize(Vector3CrossProduct(toCam, outRight));
		return true;
	}

	void DrawCelestialDisc(Camera camera, Vector3 worldPos, float radius, Color color, int segments = 12)
	{
		if (color.a < 1 || radius <= 0.01f)
		{
			return;
		}
		Vector3 right{}, up{};
		if (!BillboardBasis(camera, worldPos, right, up))
		{
			return;
		}

		rlBegin(RL_TRIANGLES);
		for (int i = 0; i < segments; ++i)
		{
			const float a0 = (static_cast<float>(i) / static_cast<float>(segments)) * (2.0f * PI);
			const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * (2.0f * PI);
			const Vector3 p0 = Vector3Add(worldPos,
				Vector3Add(Vector3Scale(right, std::cos(a0) * radius), Vector3Scale(up, std::sin(a0) * radius)));
			const Vector3 p1 = Vector3Add(worldPos,
				Vector3Add(Vector3Scale(right, std::cos(a1) * radius), Vector3Scale(up, std::sin(a1) * radius)));
			rlColor4ub(color.r, color.g, color.b, color.a);
			rlVertex3f(worldPos.x, worldPos.y, worldPos.z);
			rlColor4ub(color.r, color.g, color.b, color.a);
			rlVertex3f(p0.x, p0.y, p0.z);
			rlColor4ub(color.r, color.g, color.b, color.a);
			rlVertex3f(p1.x, p1.y, p1.z);
		}
		rlEnd();
	}

	// Soft corona/glow: center keeps color.a, rim alpha → 0 (no hard ring).
	// additive=true: caller must set RL_BLEND_ADDITIVE around this draw (sun only).
	void DrawCelestialGlowRadial(Camera camera, Vector3 worldPos, float radius, Color color,
		int segments = 20)
	{
		if (color.a < 1 || radius <= 0.01f)
		{
			return;
		}
		Vector3 right{}, up{};
		if (!BillboardBasis(camera, worldPos, right, up))
		{
			return;
		}

		rlBegin(RL_TRIANGLES);
		for (int i = 0; i < segments; ++i)
		{
			const float a0 = (static_cast<float>(i) / static_cast<float>(segments)) * (2.0f * PI);
			const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * (2.0f * PI);
			const Vector3 p0 = Vector3Add(worldPos,
				Vector3Add(Vector3Scale(right, std::cos(a0) * radius), Vector3Scale(up, std::sin(a0) * radius)));
			const Vector3 p1 = Vector3Add(worldPos,
				Vector3Add(Vector3Scale(right, std::cos(a1) * radius), Vector3Scale(up, std::sin(a1) * radius)));
			rlColor4ub(color.r, color.g, color.b, color.a);
			rlVertex3f(worldPos.x, worldPos.y, worldPos.z);
			rlColor4ub(color.r, color.g, color.b, 0);
			rlVertex3f(p0.x, p0.y, p0.z);
			rlColor4ub(color.r, color.g, color.b, 0);
			rlVertex3f(p1.x, p1.y, p1.z);
		}
		rlEnd();
	}

	// Moon phase as lit disc region (crescent / quarter / gibbous) — not a pizza wedge.
	// illum 0=new … 1=full. lightAngleRad rotates billboard so +X faces the sun projection.
	void DrawCelestialMoonPhase(Camera camera, Vector3 worldPos, float radius, Color litColor,
		float illum, float lightAngleRad, Color softShade, int strips = 24)
	{
		illum = std::clamp(illum, 0.0f, 1.0f);
		if (radius <= 0.01f)
		{
			return;
		}
		Vector3 right{}, up{};
		if (!BillboardBasis(camera, worldPos, right, up))
		{
			return;
		}

		const float lc = std::cos(lightAngleRad);
		const float ls = std::sin(lightAngleRad);
		const Vector3 lightRight = Vector3Add(Vector3Scale(right, lc), Vector3Scale(up, ls));
		const Vector3 lightUp = Vector3Add(Vector3Scale(right, -ls), Vector3Scale(up, lc));

		auto point = [&](float x, float y) {
			return Vector3Add(worldPos,
				Vector3Add(Vector3Scale(lightRight, x), Vector3Scale(lightUp, y)));
		};

		// Optional soft unlit disc (night only — caller passes a≈0 by day).
		if (softShade.a > 0)
		{
			DrawCelestialDisc(camera, worldPos, radius, softShade, 16);
		}

		if (litColor.a < 1 || illum < 0.03f)
		{
			return;
		}

		// Lit from terminator → +X (sun side) in the rotated light frame.
		rlBegin(RL_TRIANGLES);
		for (int i = 0; i < strips; ++i)
		{
			const float t0 = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(strips);
			const float t1 = -1.0f + 2.0f * static_cast<float>(i + 1) / static_cast<float>(strips);
			const float y0 = t0 * radius;
			const float y1 = t1 * radius;
			const float xC0 = std::sqrt(std::max(0.0f, radius * radius - y0 * y0));
			const float xC1 = std::sqrt(std::max(0.0f, radius * radius - y1 * y1));
			const float xA0 = (1.0f - 2.0f * illum) * xC0;
			const float xB0 = xC0;
			const float xA1 = (1.0f - 2.0f * illum) * xC1;
			const float xB1 = xC1;
			if (xB0 - xA0 < 0.001f * radius && xB1 - xA1 < 0.001f * radius)
			{
				continue;
			}

			const Vector3 p00 = point(xA0, y0);
			const Vector3 p10 = point(xB0, y0);
			const Vector3 p01 = point(xA1, y1);
			const Vector3 p11 = point(xB1, y1);
			rlColor4ub(litColor.r, litColor.g, litColor.b, litColor.a);
			rlVertex3f(p00.x, p00.y, p00.z);
			rlColor4ub(litColor.r, litColor.g, litColor.b, litColor.a);
			rlVertex3f(p10.x, p10.y, p10.z);
			rlColor4ub(litColor.r, litColor.g, litColor.b, litColor.a);
			rlVertex3f(p11.x, p11.y, p11.z);

			rlColor4ub(litColor.r, litColor.g, litColor.b, litColor.a);
			rlVertex3f(p00.x, p00.y, p00.z);
			rlColor4ub(litColor.r, litColor.g, litColor.b, litColor.a);
			rlVertex3f(p11.x, p11.y, p11.z);
			rlColor4ub(litColor.r, litColor.g, litColor.b, litColor.a);
			rlVertex3f(p01.x, p01.y, p01.z);
		}
		rlEnd();
	}

	float MoonLightAngleOnBillboard(Camera camera, Vector3 moonWorldPos, Vector3 moonDir, Vector3 sunDir)
	{
		Vector3 right{}, up{};
		if (!BillboardBasis(camera, moonWorldPos, right, up))
		{
			return 0.0f;
		}
		// Project sun direction onto the moon billboard plane.
		const Vector3 n = Vector3Normalize(moonDir);
		Vector3 sunFlat = Vector3Subtract(sunDir, Vector3Scale(n, Vector3DotProduct(sunDir, n)));
		if (Vector3LengthSqr(sunFlat) < 1.0e-6f)
		{
			return 0.0f;
		}
		sunFlat = Vector3Normalize(sunFlat);
		return std::atan2(Vector3DotProduct(sunFlat, up), Vector3DotProduct(sunFlat, right));
	}

	// Unit dir in equatorial frame (pole = CelestialPoleAxis), then sidereal spin.
	Vector3 EquatorialDir(float raDeg, float decDeg)
	{
		const Vector3 pole = CelestialPoleAxis();
		// Pick a stable RA=0 reference on the equator.
		Vector3 ref = Vector3CrossProduct(Vector3{ 1.0f, 0.0f, 0.0f }, pole);
		if (Vector3LengthSqr(ref) < 0.001f)
		{
			ref = Vector3CrossProduct(Vector3{ 0.0f, 0.0f, 1.0f }, pole);
		}
		ref = Vector3Normalize(ref);
		const Vector3 east = Vector3Normalize(Vector3CrossProduct(pole, ref));
		const float ra = DegToRad(raDeg);
		const float dec = DegToRad(std::clamp(decDeg, -89.0f, 89.0f));
		const float cd = std::cos(dec);
		return Vector3Normalize(Vector3Add(
			Vector3Add(Vector3Scale(ref, cd * std::cos(ra)), Vector3Scale(east, cd * std::sin(ra))),
			Vector3Scale(pole, std::sin(dec))));
	}

	// East / north tangent basis at a unit celestial direction (north toward pole).
	void CelestialTangentBasis(Vector3 center, Vector3& outEast, Vector3& outNorth)
	{
		const Vector3 pole = CelestialPoleAxis();
		Vector3 east = Vector3CrossProduct(pole, center);
		if (Vector3LengthSqr(east) < 1.0e-8f)
		{
			Vector3 ref = Vector3CrossProduct(Vector3{ 1.0f, 0.0f, 0.0f }, pole);
			if (Vector3LengthSqr(ref) < 0.001f)
			{
				ref = Vector3CrossProduct(Vector3{ 0.0f, 0.0f, 1.0f }, pole);
			}
			east = Vector3CrossProduct(Vector3Normalize(ref), pole);
		}
		outEast = Vector3Normalize(east);
		outNorth = Vector3Normalize(Vector3CrossProduct(center, outEast));
	}

	// Exponential map: preserves angular distance from center for offsets in radians.
	Vector3 ExpMapOnSphere(Vector3 center, Vector3 east, Vector3 north, float oxRad, float oyRad)
	{
		center = Vector3Normalize(center);
		const float theta = std::sqrt(oxRad * oxRad + oyRad * oyRad);
		if (theta < 1.0e-6f)
		{
			return center;
		}
		const Vector3 tangent = Vector3Scale(
			Vector3Add(Vector3Scale(east, oxRad), Vector3Scale(north, oyRad)),
			1.0f / theta);
		return Vector3Normalize(Vector3Add(
			Vector3Scale(center, std::cos(theta)),
			Vector3Scale(tangent, std::sin(theta))));
	}

	Color ConstellationToneColor(const std::string& tone, bool& known)
	{
		known = true;
		if (tone == "amber") return Color{ 255, 200, 120, 255 };
		if (tone == "cream") return Color{ 255, 245, 220, 255 };
		if (tone == "rust") return Color{ 220, 140, 100, 255 };
		if (tone == "blue") return Color{ 160, 190, 255, 255 };
		if (tone == "gold") return Color{ 255, 215, 130, 255 };
		if (tone == "blue_white") return Color{ 180, 205, 255, 255 };
		if (tone == "warm_white") return Color{ 255, 245, 230, 255 };
		if (tone == "cool_white") return Color{ 220, 230, 255, 255 };
		if (tone == "white") return Color{ 235, 238, 255, 255 };
		known = false;
		return Color{ 255, 245, 230, 255 }; // warm_white fallback
	}

	bool EndsWithJson(const std::string& path)
	{
		if (path.size() < 5)
		{
			return false;
		}
		const std::string ext = path.substr(path.size() - 5);
		return ext == ".json" || ext == ".JSON";
	}

	float PlanetAmpDegForState(int state)
	{
		state = std::clamp(state, 0, 9);
		const float t = static_cast<float>(state) / 9.0f;
		return kPlanetAmpS0Deg + (kPlanetAmpS9Deg - kPlanetAmpS0Deg) * t;
	}

	// Rest-frame narrative center from orrery table (no RA/Dec ladder).
	Vector3 PlanetRefRestDir(int state, int frame)
	{
		state = std::clamp(state, 0, 9);
		frame = std::clamp(frame, 0, 7);
		const float dx = static_cast<float>(kOrreryOffsets[state][frame][0]);
		const float dy = static_cast<float>(kOrreryOffsets[state][frame][1]);
		const float raRef = std::atan2(dx, -dy) * (180.0f / PI);
		const float decRef = kPlanetEclipticDecDeg + kPlanetInclDeg[frame];
		return EquatorialDir(raRef, decRef);
	}

	// Small lon/lat loop around refDir; combined |offset| capped at ampDeg (anchored apparent orbit).
	Vector3 LocalInclinedOrbitalMotion(Vector3 refDir, int frame, double tDays, float ampDeg)
	{
		frame = std::clamp(frame, 0, 7);
		ampDeg = std::max(0.0f, ampDeg);
		Vector3 forward = Vector3Normalize(refDir);
		if (Vector3LengthSqr(forward) < 1.0e-8f || ampDeg < 1.0e-4f)
		{
			return forward;
		}

		const Vector3 pole = CelestialPoleAxis();
		Vector3 right = Vector3CrossProduct(pole, forward);
		if (Vector3LengthSqr(right) < 1.0e-6f)
		{
			right = Vector3CrossProduct(Vector3{ 1.0f, 0.0f, 0.0f }, forward);
			if (Vector3LengthSqr(right) < 1.0e-6f)
			{
				right = Vector3CrossProduct(Vector3{ 0.0f, 0.0f, 1.0f }, forward);
			}
		}
		right = Vector3Normalize(right);
		const Vector3 up = Vector3Normalize(Vector3CrossProduct(forward, right));

		double phase = tDays * static_cast<double>(kPlanetMeanMotion[frame])
			+ static_cast<double>(kPlanetPhase0[frame]);
		phase -= std::floor(phase);
		const float ang = static_cast<float>(phase) * (2.0f * PI);
		const float lon = ampDeg * std::cos(ang);
		const float lat = ampDeg * kPlanetLatScale[frame]
			* std::sin(ang + kPlanetNodeRad[frame]);

		Vector3 offset = Vector3Add(Vector3Scale(right, lon), Vector3Scale(up, lat));
		const float len = Vector3Length(offset);
		if (len > ampDeg && len > 1.0e-6f)
		{
			offset = Vector3Scale(offset, ampDeg / len);
		}
		offset = Vector3Scale(offset, PI / 180.0f);
		return Vector3Normalize(Vector3Add(forward, offset));
	}

	// Rest-frame pose only (no sidereal) — used by Phase F slerp + PlanetSkyDir.
	Vector3 PlanetRestDir(int state, int frame)
	{
		const double tDays = static_cast<double>(g_britannianDayIndex)
			+ static_cast<double>(GetSmoothClockHours()) / 24.0;
		const Vector3 ref = PlanetRefRestDir(state, frame);
		const float amp = PlanetAmpDegForState(state);
		return LocalInclinedOrbitalMotion(ref, frame, tDays, amp);
	}

	// Deterministic sky dir: narrative ref + local excursion + sidereal (calendar clock only).
	Vector3 PlanetSkyDir(int state, int frame, float siderealDeg)
	{
		return RotateCelestial(PlanetRestDir(state, frame), siderealDeg);
	}

	float OrreryAnimEase(float u)
	{
		u = std::clamp(u, 0.0f, 1.0f);
		return u * u * (3.0f - 2.0f * u);
	}

	// Unit-vector short-arc slerp (handles near-parallel and near-opposite).
	Vector3 UnitSlerp(Vector3 a, Vector3 b, float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		a = Vector3Normalize(a);
		b = Vector3Normalize(b);
		float dot = Vector3DotProduct(a, b);
		dot = std::clamp(dot, -1.0f, 1.0f);

		if (dot > 0.9995f)
		{
			return Vector3Normalize(Vector3Lerp(a, b, t));
		}

		if (dot < -0.9995f)
		{
			Vector3 axis = Vector3CrossProduct(Vector3{ 1.0f, 0.0f, 0.0f }, a);
			if (Vector3LengthSqr(axis) < 1.0e-6f)
			{
				axis = Vector3CrossProduct(Vector3{ 0.0f, 1.0f, 0.0f }, a);
			}
			axis = Vector3Normalize(axis);
			const Quaternion q = QuaternionFromAxisAngle(axis, PI * t);
			return Vector3Normalize(Vector3RotateByQuaternion(a, q));
		}

		const float theta = std::acos(dot);
		const float sinTheta = std::sin(theta);
		const float w1 = std::sin((1.0f - t) * theta) / sinTheta;
		const float w2 = std::sin(t * theta) / sinTheta;
		return Vector3Normalize(Vector3Add(Vector3Scale(a, w1), Vector3Scale(b, w2)));
	}

	Color LerpColorRGB(Color a, Color b, float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return Color{
			static_cast<unsigned char>(a.r + (b.r - a.r) * t),
			static_cast<unsigned char>(a.g + (b.g - a.g) * t),
			static_cast<unsigned char>(a.b + (b.b - a.b) * t),
			static_cast<unsigned char>(a.a + (b.a - a.a) * t)
		};
	}

	Color HorizonWarmLit(Color noonLit, Color amberLit, float elevAboveLipDeg, float warmthElDeg)
	{
		// Linear: 1 at lip (amber), 0 at warmthElDeg above (noon).
		const float warmth = 1.0f - Smoothstep(0.0f, warmthElDeg, elevAboveLipDeg);
		return LerpColorRGB(noonLit, amberLit, warmth);
	}

	// Screen sky/ground join for DRAW cull only (iso camera). Not used for sun path/amber
	// (those stay on world el=0). Returns elevation <= 0, within the dome skirt.
	float CameraVisualHorizonDeg(Camera camera)
	{
		Vector3 forward = Vector3Subtract(camera.target, camera.position);
		if (Vector3LengthSqr(forward) < 1.0e-6f)
		{
			return -kSkySkirtDeg * 0.5f;
		}
		forward = Vector3Normalize(forward);
		Vector3 flat{ forward.x, 0.0f, forward.z };
		const float flatLen = Vector3Length(flat);
		if (flatLen < 1.0e-4f)
		{
			return std::clamp(
				RadToDeg(std::asin(std::clamp(forward.y, -1.0f, 1.0f))) * 0.35f,
				-kSkySkirtDeg,
				kWorldHorizonDeg);
		}
		flat = Vector3Scale(flat, 1.0f / flatLen);
		const float height = std::max(0.5f, camera.position.y - camera.target.y);
		const float farDist = std::max(height * 5.0f, 60.0f);
		const Vector3 toFar = Vector3Normalize(Vector3{
			flat.x * farDist,
			-height,
			flat.z * farDist
		});
		const float el = RadToDeg(std::asin(std::clamp(toFar.y, -1.0f, 1.0f)));
		return std::clamp(el, -kSkySkirtDeg, kWorldHorizonDeg);
	}

	void AzElFromDir(Vector3 dir, float& outAz, float& outEl)
	{
		dir = Vector3Normalize(dir);
		outEl = RadToDeg(std::asin(std::clamp(dir.y, -1.0f, 1.0f)));
		outAz = RadToDeg(std::atan2(dir.x, dir.z));
		if (outAz < 0.0f)
		{
			outAz += 360.0f;
		}
	}

	float UnwrapAngleToward(float theta, float reference)
	{
		while (theta - reference > PI)
		{
			theta -= 2.0f * PI;
		}
		while (theta - reference < -PI)
		{
			theta += 2.0f * PI;
		}
		return theta;
	}

	// Weather 10.3 D: small-circle through rise / culmination / set; Weather 10.5 peak is seasonal.
	struct SunDayCircle
	{
		Vector3 center{};
		Vector3 u{};
		Vector3 v{};
		float radius = 0.0f;
		float thetaRise = 0.0f;
		float thetaPeak = 0.0f;
		float thetaSet = 0.0f;
		float dThetaDhRise = 0.0f;
		float dThetaDhSet = 0.0f;
		bool ok = false;
	};

	// U7R convention: day 0 = spring equinox; summer max at day 84. Not Black Gate lore.
	// Weather 14 must reuse this annual phase (climate may lag).
	float SeasonalSunPeakElDegAt(double tDays)
	{
		const double phase = (tDays - kSeasonalSummerDayIndex) / kBritannianYearDays;
		return kSunPeakElDeg
			+ kSunPeakElSeasonAmpDeg * static_cast<float>(std::cos(phase * 2.0 * PI));
	}

	float SeasonalSunPeakElDeg()
	{
		const double tDays = static_cast<double>(g_britannianDayIndex)
			+ static_cast<double>(GetSmoothClockHours()) / 24.0;
		return SeasonalSunPeakElDegAt(tDays);
	}

	float SeasonalSunriseHour()
	{
		return kDawnSunRiseHour; // Weather 14 may vary; lighting stays civil-fixed in 10.5
	}

	float SeasonalSunsetHour()
	{
		return kDuskSunSetHour;
	}

	float CivilDayFraction(unsigned int month, unsigned int day, float hourInDay)
	{
		month = std::clamp(month, 1u, 12u);
		day = std::clamp(day, 1u, 28u);
		return static_cast<float>(month - 1u) * 28.0f
			+ static_cast<float>(day - 1u)
			+ hourInDay / 24.0f;
	}

	SunDayCircle BuildSunDayCircle(float peakElDeg)
	{
		SunDayCircle sc{};
		const float peakEl = std::clamp(peakElDeg, 1.0f, 89.0f);
		const Vector3 rise = SkyDirFromAzEl(kSunRiseAzDeg, 0.0f);
		const Vector3 peak = SkyDirFromAzEl(kSunPeakAzDeg, peakEl);
		const Vector3 set = SkyDirFromAzEl(kSunSetAzDeg, 0.0f);

		Vector3 n = Vector3CrossProduct(
			Vector3Subtract(peak, rise), Vector3Subtract(set, rise));
		if (Vector3LengthSqr(n) < 1.0e-10f)
		{
			return sc;
		}
		n = Vector3Normalize(n);
		float d = Vector3DotProduct(n, rise);
		// Prefer plane so circle center is below the day arc (peak above center).
		if (Vector3DotProduct(n, peak) < d)
		{
			n = Vector3Scale(n, -1.0f);
			d = -d;
		}
		d = std::clamp(d, -0.999f, 0.999f);
		sc.center = Vector3Scale(n, d);
		sc.radius = std::sqrt(std::max(0.0f, 1.0f - d * d));
		if (sc.radius < 1.0e-4f)
		{
			return sc;
		}

		Vector3 u = Vector3Subtract(rise, sc.center);
		if (Vector3LengthSqr(u) < 1.0e-10f)
		{
			return sc;
		}
		u = Vector3Normalize(u);
		Vector3 v = Vector3Normalize(Vector3CrossProduct(n, u));

		auto thetaOf = [&](Vector3 p) {
			const Vector3 f = Vector3Subtract(p, sc.center);
			return std::atan2(Vector3DotProduct(f, v), Vector3DotProduct(f, u));
		};

		sc.thetaRise = 0.0f;
		sc.thetaPeak = UnwrapAngleToward(thetaOf(peak), 0.0f);
		if (sc.thetaPeak < 0.0f)
		{
			v = Vector3Scale(v, -1.0f);
			sc.thetaPeak = -sc.thetaPeak;
		}
		sc.v = v;
		sc.u = u;
		sc.thetaSet = UnwrapAngleToward(thetaOf(set), sc.thetaPeak);
		if (sc.thetaSet < sc.thetaPeak)
		{
			sc.thetaSet += 2.0f * PI;
		}

		const float riseH = SeasonalSunriseHour();
		const float setH = SeasonalSunsetHour();
		const float riseSpan = std::max(1.0e-3f, kSunCulminationHour - riseH);
		const float setSpan = std::max(1.0e-3f, setH - kSunCulminationHour);
		sc.dThetaDhRise = (sc.thetaPeak - sc.thetaRise) / riseSpan;
		sc.dThetaDhSet = (sc.thetaSet - sc.thetaPeak) / setSpan;
		sc.ok = true;
		return sc;
	}

	// Day-circle theta for VISUAL sun skirts / day arc. Overnight uses dual extrapolation
	// (acceptable here: only feeds SunAzElFromDayCircle join samples for sun Hermite).
	float SunThetaForHour(const SunDayCircle& sc, float h)
	{
		const float riseH = SeasonalSunriseHour();
		const float setH = SeasonalSunsetHour();
		if (h <= riseH)
		{
			return sc.thetaRise + sc.dThetaDhRise * (h - riseH);
		}
		if (h < kSunCulminationHour)
		{
			const float u = (h - riseH)
				/ std::max(1.0e-3f, kSunCulminationHour - riseH);
			return sc.thetaRise + (sc.thetaPeak - sc.thetaRise) * u;
		}
		if (h <= setH)
		{
			const float u = (h - kSunCulminationHour)
				/ std::max(1.0e-3f, setH - kSunCulminationHour);
			return sc.thetaPeak + (sc.thetaSet - sc.thetaPeak) * u;
		}
		return sc.thetaSet + sc.dThetaDhSet * (h - setH);
	}

	// Moon placement: continuous overnight theta (no midnight branch jump). Same day pieces as sun.
	float SunThetaForMoonPlacement(const SunDayCircle& sc, float h)
	{
		const float riseH = SeasonalSunriseHour();
		const float setH = SeasonalSunsetHour();
		if (h >= riseH && h <= setH)
		{
			if (h < kSunCulminationHour)
			{
				const float u = (h - riseH)
					/ std::max(1.0e-3f, kSunCulminationHour - riseH);
				return sc.thetaRise + (sc.thetaPeak - sc.thetaRise) * u;
			}
			const float u = (h - kSunCulminationHour)
				/ std::max(1.0e-3f, setH - kSunCulminationHour);
			return sc.thetaPeak + (sc.thetaSet - sc.thetaPeak) * u;
		}

		const float nightSpan = (24.0f - setH) + riseH;
		float t = (h >= setH)
			? (h - setH) / nightSpan
			: ((h + 24.0f) - setH) / nightSpan;
		t = std::clamp(t, 0.0f, 1.0f);

		const float p0 = sc.thetaSet;
		const float p1 = sc.thetaRise + 2.0f * PI; // same sense as day arc
		float m0 = sc.dThetaDhSet * nightSpan;
		float m1 = sc.dThetaDhRise * nightSpan;
		LimitMonotoneHermiteTangents(p0, p1, m0, m1);
		return Hermite1D(t, p0, p1, m0, m1);
	}

	Vector3 SunDirOnDayCircle(const SunDayCircle& sc, float theta)
	{
		const Vector3 radial = Vector3Add(
			Vector3Scale(sc.u, sc.radius * std::cos(theta)),
			Vector3Scale(sc.v, sc.radius * std::sin(theta)));
		return Vector3Normalize(Vector3Add(sc.center, radial));
	}

	// Modelo A moon placement reference on day circle; overnight θ is continuous + monotone.
	// Visual sun keeps SunAzElFromClock Hermite — do not route moons through that path.
	// Caller supplies the seasonal circle for this civil instant (shared sun+moons / per trail sample).
	Vector3 SunDirForMoonPlacement(float clockHours, const SunDayCircle& sc)
	{
		float h = std::fmod(clockHours, 24.0f);
		if (h < 0.0f)
		{
			h += 24.0f;
		}
		if (!sc.ok)
		{
			return SkyDirFromAzEl(kSunPeakAzDeg, kSunPeakElDeg);
		}
		return SunDirOnDayCircle(sc, SunThetaForMoonPlacement(sc, h));
	}

	void SunAzElFromDayCircle(float h, const SunDayCircle& sc, float& outAz, float& outEl)
	{
		if (!sc.ok)
		{
			outAz = kSunPeakAzDeg;
			outEl = kSunPeakElDeg;
			return;
		}
		AzElFromDir(SunDirOnDayCircle(sc, SunThetaForHour(sc, h)), outAz, outEl);
	}

	// Day+twilight: small-circle clock path. Night: preserved Hermite with C1 dir joins at skirts.
	void SunAzElFromClock(float clockHours, const SunDayCircle& sc, float& outAz, float& outEl)
	{
		float h = std::fmod(clockHours, 24.0f);
		if (h < 0.0f)
		{
			h += 24.0f;
		}

		if (h >= kDawnSkirtStartHour && h < kDuskSkirtEndHour)
		{
			SunAzElFromDayCircle(h, sc, outAz, outEl);
			return;
		}

		float azDusk = kSunSetAzDeg;
		float elDusk = -kSkySkirtDeg;
		float azDawn = kSunRiseAzDeg;
		float elDawn = -kSkySkirtDeg;
		float azDuskNext = azDusk;
		float elDuskNext = elDusk;
		float azDawnPrev = azDawn;
		float elDawnPrev = elDawn;
		if (sc.ok)
		{
			SunAzElFromDayCircle(kDuskSkirtEndHour, sc, azDusk, elDusk);
			SunAzElFromDayCircle(kDawnSkirtStartHour, sc, azDawn, elDawn);
			const float eps = 0.02f;
			SunAzElFromDayCircle(kDuskSkirtEndHour + eps, sc, azDuskNext, elDuskNext);
			SunAzElFromDayCircle(kDawnSkirtStartHour - eps, sc, azDawnPrev, elDawnPrev);
		}

		const float nightSpanHours =
			(24.0f - kDuskSkirtEndHour) + kDawnSkirtStartHour;
		float t = (h >= kDuskSkirtEndHour)
			? (h - kDuskSkirtEndHour) / nightSpanHours
			: ((h + 24.0f) - kDuskSkirtEndHour) / nightSpanHours;
		t = std::clamp(t, 0.0f, 1.0f);

		// Tangents wrt night parameter t from day-circle 3D motion at skirts (C1 on dir).
		auto unwrapDelta = [](float a1, float a0) {
			float d = a1 - a0;
			if (d > 180.0f)
			{
				d -= 360.0f;
			}
			else if (d < -180.0f)
			{
				d += 360.0f;
			}
			return d;
		};
		const float epsH = 0.02f;
		const float elM0 = ((elDuskNext - elDusk) / epsH) * nightSpanHours;
		const float elM1 = ((elDawn - elDawnPrev) / epsH) * nightSpanHours;
		const float azM0 = (unwrapDelta(azDuskNext, azDusk) / epsH) * nightSpanHours;
		float az1 = azDawn;
		while (az1 < azDusk)
		{
			az1 += 360.0f; // long westbound night arc
		}
		const float azM1 = (unwrapDelta(azDawn, azDawnPrev) / epsH) * nightSpanHours;

		outEl = Hermite1D(t, elDusk, elDawn, elM0, elM1);
		outAz = NormalizeDeg360(Hermite1D(t, azDusk, az1, azM0, azM1));
	}

	// Normalize civil time, build seasonal circle for that instant, then sun+phase share it.
	void EvaluateMoonsAtCivil(unsigned int month, unsigned int day, float hourInDay,
		MoonState& outTrammel, MoonState& outFelucca)
	{
		NormalizeSampleCivilTime(month, day, hourInDay);
		const float tDays = CivilDayFraction(month, day, hourInDay);
		const SunDayCircle sc = BuildSunDayCircle(SeasonalSunPeakElDegAt(static_cast<double>(tDays)));
		EvaluateMoons(SunDirForMoonPlacement(hourInDay, sc), outTrammel, outFelucca, month, day, hourInDay);
	}

	void MoonBoundaryMotion(unsigned int month, unsigned int day, float hourA, float hourB, float dtHours,
		float& outTramDeg, float& outFelDeg, float& outTramDegPerH, float& outFelDegPerH)
	{
		MoonState tramA{};
		MoonState felA{};
		MoonState tramB{};
		MoonState felB{};
		EvaluateMoonsAtCivil(month, day, hourA, tramA, felA);
		EvaluateMoonsAtCivil(month, day, hourB, tramB, felB);
		outTramDeg = DirAngleDeg(tramA.dir, tramB.dir);
		outFelDeg = DirAngleDeg(felA.dir, felB.dir);
		const float invDt = 1.0f / std::max(dtHours, 1.0e-6f);
		outTramDegPerH = outTramDeg * invDt;
		outFelDegPerH = outFelDeg * invDt;
	}

	Vector3 SunDirFromClock(float clockHours, const SunDayCircle& sc)
	{
		float az = 0.0f;
		float el = 0.0f;
		SunAzElFromClock(clockHours, sc, az, el);
		return SkyDirFromAzEl(az, el);
	}

	// Continuous 0..1 day amount — same windows as MainState / GetDayNightAmount.
	float SkyDayAmount()
	{
		return GetDayNightAmount();
	}

	bool SkyFluffUsesStormTint(WeatherType type)
	{
		return type == WeatherType::Rain
			|| type == WeatherType::Snow
			|| type == WeatherType::Overcast;
	}

	void DrawTexturedXZQuad(const Texture2D& tex, Vector3 center, float halfX, float halfZ, Color tint)
	{
		if (tex.id == 0)
		{
			return;
		}
		const float y = center.y;
		rlSetTexture(tex.id);
		rlBegin(RL_QUADS);
		rlColor4ub(tint.r, tint.g, tint.b, tint.a);
		rlNormal3f(0.0f, 1.0f, 0.0f);
		rlTexCoord2f(0.0f, 1.0f);
		rlVertex3f(center.x - halfX, y, center.z - halfZ);
		rlTexCoord2f(0.0f, 0.0f);
		rlVertex3f(center.x - halfX, y, center.z + halfZ);
		rlTexCoord2f(1.0f, 0.0f);
		rlVertex3f(center.x + halfX, y, center.z + halfZ);
		rlTexCoord2f(1.0f, 1.0f);
		rlVertex3f(center.x + halfX, y, center.z - halfZ);
		rlEnd();
		rlSetTexture(0);
	}
}

void WeatherSystem::Init()
{
	m_type = WeatherType::Clear;
	m_phase = WeatherPhase::Idle;
	m_intensity = WeatherIntensity::Medium;
	m_remainingMinutes = 0;
	m_hasEggOrigin = false;
	m_eggObjectId = -1;
	m_manualOverride = false;
	m_manualOrigin = { 0, 0, 0 };
	m_pending = {};
	m_music.musicRainTrack = 4;
	m_music.musicSnowTrack = 5;
	m_particles.assign(kMaxParticleSlots, Particle{});
	m_edgeClouds.assign(kMaxEdgeClouds, EdgeCloud{});
	m_skyClouds.assign(kMaxSkyClouds, SkyCloud{});
	ClearParticles();
	ClearEdgeClouds();
	ClearSkyClouds();
	m_spawnAccumulator = 0;
	m_skySpawnAccumulator = 0;
	m_flashTimer = 0;
	m_flashCooldown = 0;
	m_weatherTickAccum = 0;
	m_fogFade = 0;
	m_fogIntensityScale = 1.0f;
	m_overcastFade = 0;
	m_fogWasActive = false;
	m_targetCount = 0;
	m_bursts = 0;
	m_delay = 0;
	m_direction = 0;
	// Wind starts Off; picker / storm seed / Lua turn it on.
	m_windDir = 0;
	m_windYawDeg = 0;
	m_windSpeed = WeatherWindSpeed::Off;
	m_stormFlag = 0;
	m_hasCamera = false;
	m_orreryState = 0;
	m_orreryAnimActive = false;
	m_orreryAnimDuration = 0.0f;
	m_orreryAnimElapsed = 0.0f;
	StopWeatherMusicIfPlaying();
	ConfigureEffectParams(WeatherType::Clear, WeatherIntensity::Medium);
	RefreshOrreryStateFromFlags();
	LoadConstellations();
	BuildConstellationDirections();
	BuildProceduralStars();
}

void WeatherSystem::Shutdown()
{
	m_pending = {};
	ClearWeather(false);
}

void WeatherSystem::SetDrawCelestialPathTrail(bool enabled)
{
	m_drawCelestialPathTrail = enabled;
	if (m_drawCelestialPathTrail)
	{
		RunSeasonalSunDiagnostics();
	}
}

void WeatherSystem::ToggleDrawCelestialPathTrail()
{
	SetDrawCelestialPathTrail(!m_drawCelestialPathTrail);
}

void WeatherSystem::SetDrawMoonPathTrail(bool enabled)
{
	m_drawMoonPathTrail = enabled;
	if (m_drawMoonPathTrail)
	{
		RunLunarKinematicsDiagnostics();
	}
}

void WeatherSystem::ToggleDrawMoonPathTrail()
{
	SetDrawMoonPathTrail(!m_drawMoonPathTrail);
}

void WeatherSystem::RunSeasonalSunDiagnostics()
{
	const float peakNow = SeasonalSunPeakElDeg();
	const double tDays = static_cast<double>(g_britannianDayIndex)
		+ static_cast<double>(GetSmoothClockHours()) / 24.0;
	char buf[320];
	std::snprintf(buf, sizeof(buf),
		"Seasonal sun: tDays=%.2f peakNow=%.2f° | peaks d0=%.1f d84=%.1f d168=%.1f d252=%.1f "
		"(spring eq / summer / autumn eq / winter)",
		tDays, peakNow,
		SeasonalSunPeakElDegAt(0.0),
		SeasonalSunPeakElDegAt(84.0),
		SeasonalSunPeakElDegAt(168.0),
		SeasonalSunPeakElDegAt(252.0));
	Log(buf);
	AddConsoleString(buf);

	// 3D Hermite skirt joins at winter / equinox / summer peaks (dir + angular speed).
	constexpr float kDt = 0.02f;
	auto skirtCheck = [&](float peakEl, const char* tag) {
		const SunDayCircle sc = BuildSunDayCircle(peakEl);
		if (!sc.ok)
		{
			return;
		}
		const float dusk = kDuskSkirtEndHour;
		const float dawn = kDawnSkirtStartHour;
		const Vector3 d0 = SunDirFromClock(dusk - kDt, sc);
		const Vector3 d1 = SunDirFromClock(dusk, sc);
		const Vector3 d2 = SunDirFromClock(dusk + kDt, sc);
		const Vector3 a0 = SunDirFromClock(dawn - kDt, sc);
		const Vector3 a1 = SunDirFromClock(dawn, sc);
		const Vector3 a2 = SunDirFromClock(dawn + kDt, sc);
		const float duskPre = DirAngleDeg(d0, d1) / kDt;
		const float duskPost = DirAngleDeg(d1, d2) / kDt;
		const float dawnPre = DirAngleDeg(a0, a1) / kDt;
		const float dawnPost = DirAngleDeg(a1, a2) / kDt;
		const float duskRatio = duskPost / std::max(duskPre, 1.0e-3f);
		const float dawnRatio = dawnPost / std::max(dawnPre, 1.0e-3f);
		const bool fail = duskRatio > 3.0f || dawnRatio > 3.0f
			|| duskRatio < (1.0f / 3.0f) || dawnRatio < (1.0f / 3.0f);
		char line[256];
		std::snprintf(line, sizeof(line),
			"  Hermite %s peak=%.1f° dusk °/h %.1f→%.1f (x%.2f) dawn %.1f→%.1f (x%.2f)%s",
			tag, peakEl, duskPre, duskPost, duskRatio, dawnPre, dawnPost, dawnRatio,
			fail ? " FAIL" : " ok");
		Log(line);
		AddConsoleString(line);
	};
	skirtCheck(SeasonalSunPeakElDegAt(252.0), "winter");
	skirtCheck(SeasonalSunPeakElDegAt(0.0), "equinox");
	skirtCheck(SeasonalSunPeakElDegAt(84.0), "summer");
}

void WeatherSystem::RunLunarKinematicsDiagnostics()
{
	const SunDayCircle sc = BuildSunDayCircle(SeasonalSunPeakElDeg());
	if (!sc.ok)
	{
		Log("Lunar kinematics: sun day-circle unavailable");
		return;
	}

	const float riseH = SeasonalSunriseHour();
	const float setH = SeasonalSunsetHour();
	const float nightSpan = (24.0f - setH) + riseH;
	const float p0 = sc.thetaSet;
	const float p1 = sc.thetaRise + 2.0f * PI;
	float m0 = sc.dThetaDhSet * nightSpan;
	float m1 = sc.dThetaDhRise * nightSpan;
	LimitMonotoneHermiteTangents(p0, p1, m0, m1);

	float minDThetaDt = 1.0e9f;
	for (int i = 0; i <= 64; ++i)
	{
		const float t = static_cast<float>(i) / 64.0f;
		minDThetaDt = std::min(minDThetaDt, Hermite1DDeriv(t, p0, p1, m0, m1));
	}

	float maxJump = 0.0f;
	Vector3 prev = SunDirForMoonPlacement(setH, sc);
	for (int step = 1; step <= 96; ++step)
	{
		const float hNight = setH + (nightSpan * static_cast<float>(step) / 96.0f);
		const float h = std::fmod(hNight, 24.0f);
		const Vector3 cur = SunDirForMoonPlacement(h, sc);
		const float jump = Vector3Length(Vector3Subtract(cur, prev));
		maxJump = std::max(maxJump, jump);
		prev = cur;
	}
	// Explicit midnight samples.
	{
		const Vector3 a = SunDirForMoonPlacement(23.99f, sc);
		const Vector3 b = SunDirForMoonPlacement(0.01f, sc);
		maxJump = std::max(maxJump, Vector3Length(Vector3Subtract(b, a)));
	}

	// Phase wrap 28→1: cycle angle continuity at hour 23.9 → next day 0.1.
	const float c28 = SmoothPhaseCycleAngleDegAt(true, 1u, 28u, 23.9f);
	unsigned int m = 1u;
	unsigned int d = 28u;
	float h = 24.1f;
	NormalizeSampleCivilTime(m, d, h);
	const float c01 = SmoothPhaseCycleAngleDegAt(true, m, d, h);
	float phaseDelta = std::fabs(c01 - c28);
	if (phaseDelta > 180.0f)
	{
		phaseDelta = 360.0f - phaseDelta;
	}

	// Moon dir continuity: compare boundary speed to equal-Δt intervals before/after.
	// Nonzero motion across ~1.2 min is legitimate; fail on anomalous speed spikes.
	constexpr float kBoundaryDtH = 0.02f; // 23.99 → 0.01
	auto moonSeg = [](unsigned int month, unsigned int day, float hourA, float hourB, float dt,
		float& tDeg, float& fDeg, float& tRate, float& fRate) {
		MoonBoundaryMotion(month, day, hourA, hourB, dt, tDeg, fDeg, tRate, fRate);
	};
	float midPreT = 0, midPreF = 0, midPreTr = 0, midPreFr = 0;
	float midBndT = 0, midBndF = 0, midBndTr = 0, midBndFr = 0;
	float midPostT = 0, midPostF = 0, midPostTr = 0, midPostFr = 0;
	moonSeg(1u, 15u, 23.99f - kBoundaryDtH, 23.99f, kBoundaryDtH, midPreT, midPreF, midPreTr, midPreFr);
	moonSeg(1u, 15u, 23.99f, 24.0f + 0.01f, kBoundaryDtH, midBndT, midBndF, midBndTr, midBndFr);
	moonSeg(1u, 16u, 0.01f, 0.01f + kBoundaryDtH, kBoundaryDtH, midPostT, midPostF, midPostTr, midPostFr);

	float wrapPreT = 0, wrapPreF = 0, wrapPreTr = 0, wrapPreFr = 0;
	float wrapBndT = 0, wrapBndF = 0, wrapBndTr = 0, wrapBndFr = 0;
	float wrapPostT = 0, wrapPostF = 0, wrapPostTr = 0, wrapPostFr = 0;
	moonSeg(1u, 28u, 23.99f - kBoundaryDtH, 23.99f, kBoundaryDtH, wrapPreT, wrapPreF, wrapPreTr, wrapPreFr);
	moonSeg(1u, 28u, 23.99f, 24.0f + 0.01f, kBoundaryDtH, wrapBndT, wrapBndF, wrapBndTr, wrapBndFr);
	// Day 28 month 1 → day 1 month 2 (not month 1 day 1).
	moonSeg(2u, 1u, 0.01f, 0.01f + kBoundaryDtH, kBoundaryDtH, wrapPostT, wrapPostF, wrapPostTr, wrapPostFr);

	auto spikeRatio = [](float boundary, float pre, float post) {
		const float neigh = std::max(std::max(pre, post), 1.0e-3f);
		return boundary / neigh;
	};
	const float midSpikeT = spikeRatio(midBndTr, midPreTr, midPostTr);
	const float midSpikeF = spikeRatio(midBndFr, midPreFr, midPostFr);
	const float wrapSpikeT = spikeRatio(wrapBndTr, wrapPreTr, wrapPostTr);
	const float wrapSpikeF = spikeRatio(wrapBndFr, wrapPreFr, wrapPostFr);
	constexpr float kSpikeFail = 3.0f;
	const bool moonContFail =
		midSpikeT > kSpikeFail || midSpikeF > kSpikeFail
		|| wrapSpikeT > kSpikeFail || wrapSpikeF > kSpikeFail;

	// Full-ish moons: max night elevation (hour 20..6) on a mid-month day.
	float tramNightMaxEl = -90.0f;
	float felNightMaxEl = -90.0f;
	for (int slot = 0; slot < 48; ++slot)
	{
		float hour = static_cast<float>(slot) * 0.5f;
		if (hour > 6.0f && hour < 20.0f)
		{
			continue;
		}
		MoonState tram{};
		MoonState fel{};
		EvaluateMoonsAtCivil(1u, 15u, hour, tram, fel);
		tramNightMaxEl = std::max(tramNightMaxEl, tram.elevationDeg);
		felNightMaxEl = std::max(felNightMaxEl, fel.elevationDeg);
	}

	char buf[384];
	std::snprintf(buf, sizeof(buf),
		"Lunar kinematics: min dθ/dt=%.4f maxSunJump=%.4f phase28→1Δ=%.2f° "
		"nightMaxEl T=%.1f F=%.1f | mid °/h T=%.1f(x%.1f) F=%.1f(x%.1f) "
		"28→1 °/h T=%.1f(x%.1f) F=%.1f(x%.1f)%s",
		minDThetaDt, maxJump, phaseDelta, tramNightMaxEl, felNightMaxEl,
		midBndTr, midSpikeT, midBndFr, midSpikeF,
		wrapBndTr, wrapSpikeT, wrapBndFr, wrapSpikeF,
		moonContFail ? " FAIL spike" : " ok");
	Log(buf);
	AddConsoleString(buf);
	if (moonContFail)
	{
		AddConsoleString("Lunar continuity: anomalous moon speed at midnight/month wrap — investigate live kinematics");
	}
}

void WeatherSystem::SetOrreryState(int state)
{
	m_orreryAnimActive = false;
	m_orreryAnimDuration = 0.0f;
	m_orreryAnimElapsed = 0.0f;
	m_orreryState = std::clamp(state, 0, 9);
}

void WeatherSystem::SetOrreryStateAnimated(int targetState, float durationSeconds)
{
	targetState = std::clamp(targetState, 0, 9);
	if (durationSeconds <= 0.0f)
	{
		SetOrreryState(targetState);
		return;
	}
	if (targetState == m_orreryState && !m_orreryAnimActive)
	{
		return;
	}

	// Capture current visual rest BEFORE writing m_orreryState (continuity if mid-anim).
	Vector3 restStart[8]{};
	if (m_orreryAnimActive && m_orreryAnimDuration > 0.0f)
	{
		const float u = std::clamp(m_orreryAnimElapsed / m_orreryAnimDuration, 0.0f, 1.0f);
		const float e = OrreryAnimEase(u);
		for (int frame = 0; frame < 8; ++frame)
		{
			const Vector3 restEnd = PlanetRestDir(m_orreryState, frame);
			restStart[frame] = UnitSlerp(m_orreryAnimRestStart[frame], restEnd, e);
		}
	}
	else
	{
		for (int frame = 0; frame < 8; ++frame)
		{
			restStart[frame] = PlanetRestDir(m_orreryState, frame);
		}
	}

	for (int frame = 0; frame < 8; ++frame)
	{
		m_orreryAnimRestStart[frame] = restStart[frame];
	}
	m_orreryState = targetState;
	m_orreryAnimDuration = durationSeconds;
	m_orreryAnimElapsed = 0.0f;
	m_orreryAnimActive = true;
}

void WeatherSystem::RefreshOrreryStateFromFlags()
{
	m_orreryAnimActive = false;
	m_orreryAnimDuration = 0.0f;
	m_orreryAnimElapsed = 0.0f;

	if (!g_ScriptingSystem)
	{
		m_orreryState = 0;
		return;
	}
	// Mirror utility_event_0481 / retail usecode (B0): count SET flags among the nine plot bits.
	static constexpr int kFlags[] = { 493, 308, 482, 599, 481, 3, 301, 4, 5 };
	int count = 0;
	for (int flag : kFlags)
	{
		if (g_ScriptingSystem->GetFlag(flag))
		{
			++count;
		}
	}
	m_orreryState = std::clamp(count, 0, 9);
}

float WeatherSystem::GetMoonLightAmount() const
{
	const float hours = GetSmoothClockHours();
	const SunDayCircle sc = BuildSunDayCircle(SeasonalSunPeakElDeg());
	const Vector3 placeSun = SunDirForMoonPlacement(hours, sc);

	MoonState tram{};
	MoonState fel{};
	EvaluateMoons(placeSun, tram, fel);

	// I_phase × V_altitude (geometric el=0), preserve relative weights; not draw-cull −22°.
	float amount = tram.illumination * tram.altitudeVis * kTrammelLightWeight
		+ fel.illumination * fel.altitudeVis * kFeluccaLightWeight;
	amount *= (1.0f - std::clamp(m_overcastFade, 0.0f, 1.0f));
	const float dayAmount = SkyDayAmount();
	// Night contribution only (pale day moons don't light the ground).
	amount *= (1.0f - dayAmount);
	return std::clamp(amount, 0.0f, 1.0f);
}

bool WeatherSystem::TypeWantsOvercast(WeatherType type) const
{
	return type == WeatherType::Snow
		|| type == WeatherType::Rain
		|| type == WeatherType::Overcast;
}

bool WeatherSystem::IsFadingOut() const
{
	return m_phase == WeatherPhase::Stopping || m_phase == WeatherPhase::Finishing;
}

bool WeatherSystem::SpawnsPrecipParticles() const
{
	return m_type == WeatherType::Rain
		|| m_type == WeatherType::Snow
		|| m_type == WeatherType::Sparkle;
}

void WeatherSystem::UpdateGameMinute()
{
	if (m_type == WeatherType::Clear && m_phase == WeatherPhase::Idle && !m_pending.active)
	{
		return;
	}

	if (m_remainingMinutes > 0 && !IsFadingOut())
	{
		--m_remainingMinutes;
		if (m_remainingMinutes <= 0)
		{
			// Do NOT wipe m_pending — picker/Lua may have queued an override.
			ClearWeather(true);
		}
	}
}

void WeatherSystem::PulseLightningFlash()
{
	m_flashTimer = 0.12f;
}

void WeatherSystem::StartUsecodeLightning()
{
	// Long enough to read. Storm blinks stay on kFlashDuration.
	m_flashTimer = 0.22f;
	m_usecodeLightningFlash = true;
}

void WeatherSystem::SetWeather(int type, int durationMinutes, bool fromEgg,
	Vector3 eggOrigin, int eggObjectId, int intensity)
{
	auto takeManualOwnership = [this]() {
		m_manualOverride = true;
		m_hasEggOrigin = false;
		m_eggObjectId = -1;
		if (g_Player)
		{
			if (U7Object* avatar = g_Player->GetAvatarObject())
			{
				m_manualOrigin = avatar->m_Pos;
				return;
			}
		}
		m_manualOrigin = { 0, 0, 0 };
	};

	if (type == 255)
	{
		// Debug/Lua clear: own the clear so nearby weather eggs don't instantly re-hatch.
		takeManualOwnership();
		m_pending = {};
		ClearWeather(true);
		return;
	}

	if (type < 0 || type > 6)
	{
		Log("WeatherSystem::SetWeather: ignoring out-of-range type " + std::to_string(type));
		return;
	}

	WeatherIntensity inten = WeatherIntensity::Medium;
	if (intensity >= 0 && intensity <= 2)
	{
		inten = static_cast<WeatherIntensity>(intensity);
	}

	const WeatherType newType = static_cast<WeatherType>(type);

	if (fromEgg)
	{
		m_manualOverride = false;
	}
	else
	{
		takeManualOwnership();
	}

	// Sparkle snaps on/off (exclusive anti-magic field).
	if (newType == WeatherType::Sparkle || m_type == WeatherType::Sparkle)
	{
		m_pending = {};
		ApplyType(newType, durationMinutes, fromEgg, eggOrigin, eggObjectId, inten);
		return;
	}

	// Same type already running: rain/snow/fog retarget intensity; others keep as-is.
	if (m_type == newType && !IsFadingOut() && m_type != WeatherType::Clear)
	{
		m_remainingMinutes = (durationMinutes <= 0) ? 6000 : durationMinutes;
		if (fromEgg)
		{
			m_hasEggOrigin = true;
			m_eggOrigin = eggOrigin;
			m_eggObjectId = eggObjectId;
		}
		else
		{
			m_hasEggOrigin = false;
			m_eggObjectId = -1;
		}
		if (newType == WeatherType::Rain || newType == WeatherType::Snow || newType == WeatherType::Fog)
		{
			m_intensity = inten;
			ConfigureEffectParams(newType, inten);
			if (newType == WeatherType::Rain || newType == WeatherType::Snow)
			{
				if (m_phase == WeatherPhase::Steady)
				{
					m_targetCount = m_maxCount;
				}
				else if (m_targetCount > m_maxCount)
				{
					m_targetCount = m_maxCount;
				}
			}
		}
		return;
	}

	// Already idle/clear: start immediately (blend fades may still drain — OK to crossfade).
	if (m_type == WeatherType::Clear && m_phase == WeatherPhase::Idle)
	{
		m_pending = {};
		ApplyType(newType, durationMinutes, fromEgg, eggOrigin, eggObjectId, inten);
		return;
	}

	// Queue B, fade out A first. Manual pending must not carry egg origin.
	m_pending.active = true;
	m_pending.type = newType;
	m_pending.intensity = inten;
	m_pending.durationMinutes = durationMinutes;
	m_pending.fromEgg = fromEgg;
	m_pending.eggOrigin = fromEgg ? eggOrigin : Vector3{ 0, 0, 0 };
	m_pending.eggObjectId = fromEgg ? eggObjectId : -1;

	if (!IsFadingOut())
	{
		ClearWeather(true);
	}
}

int WeatherSystem::ResolveMaxCount(WeatherType type, WeatherIntensity intensity) const
{
	switch (type)
	{
	case WeatherType::Snow:
	case WeatherType::Rain:
		switch (intensity)
		{
		case WeatherIntensity::Light:  return kLightParticles;
		case WeatherIntensity::Heavy:  return kHeavyParticles;
		case WeatherIntensity::Medium:
		default:                       return kTargetParticles;
		}
	case WeatherType::Sparkle:
		return kSparkleParticles;
	case WeatherType::Overcast:
	case WeatherType::Cloudy:
		return 0; // edges + palette only; no precip particles
	default:
		return 0;
	}
}

float WeatherSystem::ResolveFallSpeed(WeatherType type, WeatherIntensity intensity) const
{
	float base = 0.0f;
	if (type == WeatherType::Rain)
	{
		base = 220.0f;
	}
	else if (type == WeatherType::Snow)
	{
		base = 40.0f;
	}
	else
	{
		return 0.0f;
	}

	switch (intensity)
	{
	case WeatherIntensity::Light:  return base * 0.70f;
	case WeatherIntensity::Heavy:  return base * 1.55f;
	case WeatherIntensity::Medium:
	default:                       return base;
	}
}

int WeatherSystem::AvatarFacing8() const
{
	if (!g_Player)
	{
		return GetRandomValue(0, 7);
	}
	U7Object* avatar = g_Player->GetAvatarObject();
	if (!avatar)
	{
		return GetRandomValue(0, 7);
	}
	float deg = avatar->m_Angle;
	while (deg < 0.0f) deg += 360.0f;
	while (deg >= 360.0f) deg -= 360.0f;
	return static_cast<int>((deg + 22.5f) / 45.0f) % 8;
}

float WeatherSystem::WindSpeedScale(WeatherWindSpeed speed) const
{
	switch (speed)
	{
	case WeatherWindSpeed::Off:    return 0.0f;
	case WeatherWindSpeed::Light:  return 0.55f;
	case WeatherWindSpeed::Heavy:  return 1.45f;
	case WeatherWindSpeed::Medium:
	default:                       return 1.0f;
	}
}

float WeatherSystem::FlagAnimSpeedScale() const
{
	// Ambient breeze: Off still flutters at Light rate. Does not affect precip.
	if (m_windSpeed == WeatherWindSpeed::Off)
	{
		return WindSpeedScale(WeatherWindSpeed::Light);
	}
	return WindSpeedScale(m_windSpeed);
}

float WeatherSystem::PrecipWindDriftPixels() const
{
	// Steeper than WindSpeedScale so Heavy reads as a clear lean vs Light/Med.
	switch (m_windSpeed)
	{
	case WeatherWindSpeed::Off:    return 0.0f;
	case WeatherWindSpeed::Light:  return kPrecipWindDriftMedium * 0.75f;
	case WeatherWindSpeed::Heavy:  return kPrecipWindDriftMedium * 2.25f;
	case WeatherWindSpeed::Medium:
	default:                       return kPrecipWindDriftMedium;
	}
}

float WeatherSystem::CloudWindWorldSpeed() const
{
	// Low-band / ground shadows: Off still drifts slowly (plan).
	if (m_windSpeed == WeatherWindSpeed::Off)
	{
		return kCloudWorldSpeed * 0.28f;
	}
	return kCloudWorldSpeed * WindSpeedScale(m_windSpeed);
}

float WeatherSystem::SkyCloudWindWorldSpeed() const
{
	// High-band: Off = stationary; otherwise faster than low band.
	if (m_windSpeed == WeatherWindSpeed::Off)
	{
		return 0.0f;
	}
	return CloudWindWorldSpeed() * kSkyCloudSpeedMul;
}

float WeatherSystem::WindUnitWX() const
{
	// 0° = N (-Z): wx = sin(yaw), wz = -cos(yaw) — matches kDirWX/WZ octants.
	return std::sin(m_windYawDeg * DEG2RAD);
}

float WeatherSystem::WindUnitWZ() const
{
	return -std::cos(m_windYawDeg * DEG2RAD);
}

void WeatherSystem::UpdateWindYaw(float dt)
{
	const float target = static_cast<float>((m_windDir % 8 + 8) % 8) * 45.0f;
	float delta = target - m_windYawDeg;
	while (delta > 180.0f)
	{
		delta -= 360.0f;
	}
	while (delta < -180.0f)
	{
		delta += 360.0f;
	}
	// ~100°/s — a 45° picker step eases in under half a second.
	constexpr float kTurnDegPerSec = 100.0f;
	const float step = kTurnDegPerSec * dt;
	if (std::fabs(delta) <= step)
	{
		m_windYawDeg = target;
	}
	else
	{
		m_windYawDeg += (delta > 0.0f) ? step : -step;
	}
	while (m_windYawDeg < 0.0f)
	{
		m_windYawDeg += 360.0f;
	}
	while (m_windYawDeg >= 360.0f)
	{
		m_windYawDeg -= 360.0f;
	}
}

bool WeatherSystem::WantsWindEffects() const
{
	return m_type == WeatherType::Rain
		|| m_type == WeatherType::Snow
		|| m_type == WeatherType::Overcast
		|| m_type == WeatherType::Cloudy;
}

void WeatherSystem::SeedWindFromAvatar(WeatherIntensity intensity)
{
	m_windDir = (AvatarFacing8() + 3 + GetRandomValue(0, 2)) % 8;
	m_direction = m_windDir;
	// Do NOT snap m_windYawDeg — UpdateWindYaw lerps so flags, precip drift,
	// and edge clouds (WindUnitWX/WZ) ease into the new storm direction.
	// Map precip L/M/H (0–2) → wind Light/Medium/Heavy (1–3); never leave Off in a storm.
	m_windSpeed = static_cast<WeatherWindSpeed>(static_cast<int>(intensity) + 1);
}

void WeatherSystem::SkipWeatherBuildUp()
{
	if (m_phase != WeatherPhase::Burst && m_phase != WeatherPhase::Ramping)
		return;
	m_phase = WeatherPhase::Steady;
	m_delay = 0;
	if (SpawnsPrecipParticles())
		m_targetCount = m_maxCount;
	if (TypeWantsOvercast(m_type))
		m_overcastFade = std::max(m_overcastFade, 0.8f);
}

void WeatherSystem::SetWeatherWind(int dir, int speed)
{
	m_windDir = ((dir % 8) + 8) % 8;
	m_direction = m_windDir;
	// m_windYawDeg lerps toward the new target in UpdateWindYaw — no snap.
	if (speed >= 0 && speed <= 3)
	{
		m_windSpeed = static_cast<WeatherWindSpeed>(speed);
	}
	RetargetEdgeCloudVelocities();
	RetargetSkyCloudVelocities();
}

void WeatherSystem::RetargetEdgeCloudVelocities()
{
	// Rebuild speed magnitude only. Heading stays with UpdateEdgeClouds, which
	// re-aims along the lerped m_windYawDeg every frame (no direction snap).
	for (EdgeCloud& c : m_edgeClouds)
	{
		if (!c.active)
		{
			continue;
		}
		const float use = CloudWindWorldSpeed()
			+ static_cast<float>(GetRandomValue(0, 30)) / 10.0f;
		const float mag = std::sqrt(c.vx * c.vx + c.vz * c.vz);
		if (mag < 0.01f)
		{
			c.vx = WindUnitWX() * use;
			c.vz = WindUnitWZ() * use;
		}
		else
		{
			c.vx = (c.vx / mag) * use;
			c.vz = (c.vz / mag) * use;
		}
	}
}

void WeatherSystem::UpdateFlagCloth(float dt)
{
	(void)dt;
	// Ambient breeze: flags follow wind outdoors even in Clear when speed != Off.
	// Precip/shadows stay gated by WantsWindEffects() elsewhere.
	if (IsAvatarSheltered() || !IsWindActive())
	{
		return;
	}

	// Cloth glTF extends along local +X. DrawModelEx Y-rot maps +X → (cos θ, 0, -sin θ).
	// Wind travel is (sin φ, 0, -cos φ) with φ = m_windYawDeg, so θ = 90° − φ aligns
	// the fabric with the same direction clouds/precip use (WindUnitWX/WZ).
	float angle = 90.0f - m_windYawDeg;
	while (angle < 0.0f)
	{
		angle += 360.0f;
	}
	while (angle >= 360.0f)
	{
		angle -= 360.0f;
	}

	for (U7Object* obj : g_sortedVisibleObjects)
	{
		if (!obj || !obj->m_shapeData || !obj->m_Visible || obj->m_isContained)
		{
			continue;
		}
		const int shape = obj->m_shapeData->GetShape();
		// Flag cloth only — mast (713) stays put.
		if (shape != 222 && shape != 232 && shape != 248)
		{
			continue;
		}
		obj->m_Angle = angle;
	}
}

void WeatherSystem::ConfigureEffectParams(WeatherType type, WeatherIntensity intensity)
{
	// As thick on a wide or tall screen as on a 640x360 one.
	m_maxCount = std::min(kMaxParticleSlots, static_cast<int>(ResolveMaxCount(type, intensity) * CanvasArea() + 0.5f));
	m_fallSpeed = ResolveFallSpeed(type, intensity);
	m_firstFrame = 0;
	m_frameCount = 0;
	m_useSplashes = false;
	m_firstSplashFrame = 0;
	m_splashFrames = 0;

	switch (type)
	{
	case WeatherType::Snow:
		m_firstFrame = 13;
		m_frameCount = 8;
		// No splash: frames 21–27 are sparkle art and read as a sudden shrink/shape change.
		m_useSplashes = false;
		break;
	case WeatherType::Rain:
		m_firstFrame = 3;
		m_frameCount = 4;
		if (intensity != WeatherIntensity::Light)
		{
			m_useSplashes = true;
			m_firstSplashFrame = 7;
			m_splashFrames = 1;
		}
		break;
	case WeatherType::Sparkle:
		m_fallSpeed = 0;
		m_firstFrame = 21;
		m_frameCount = 7;
		break;
	default:
		break;
	}
}

void WeatherSystem::ApplyType(WeatherType type, int durationMinutes, bool fromEgg,
	Vector3 eggOrigin, int eggObjectId, WeatherIntensity intensity)
{
	if (type == WeatherType::Clear)
	{
		ClearWeather(false);
		return;
	}

	m_type = type;
	m_intensity = intensity;

	int minutes = durationMinutes;
	if (minutes <= 0)
	{
		minutes = 6000;
	}
	m_remainingMinutes = minutes;

	m_hasEggOrigin = fromEgg;
	m_eggOrigin = fromEgg ? eggOrigin : Vector3{ 0, 0, 0 };
	m_eggObjectId = fromEgg ? eggObjectId : -1;
	if (fromEgg)
	{
		m_manualOverride = false;
	}

	ConfigureEffectParams(type, intensity);
	ClearParticles();
	// Keep living edge clouds only if continuing storm look; otherwise clear.
	if (type == WeatherType::Fog || type == WeatherType::Sparkle)
	{
		ClearEdgeClouds();
	}
	m_spawnAccumulator = 0;
	m_flashTimer = 0;
	m_flashCooldown = GetRandomValue(2, 8) / 10.0f;
	m_weatherTickAccum = 0;

	const bool isStorm = (type == WeatherType::Rain || type == WeatherType::Snow
		|| type == WeatherType::Overcast || type == WeatherType::Cloudy);
	m_stormFlag = isStorm ? 2 : 0;
	m_targetCount = SpawnsPrecipParticles() ? (isStorm ? 1 : m_maxCount) : 0;
	m_bursts = 0;
	m_delay = (m_stormFlag * 25) / 2;
	if (isStorm)
	{
		SeedWindFromAvatar(intensity);
	}
	m_phase = m_stormFlag ? WeatherPhase::Burst : WeatherPhase::Ramping;

	if (type == WeatherType::Fog)
	{
		m_phase = WeatherPhase::Steady;
		m_delay = 0;
		m_targetCount = 0;
		m_fogWasActive = true;
		// Kick so the veil/dim read immediately; rest eases in over kFogFadeSeconds.
		if (m_fogFade < 0.28f)
		{
			m_fogFade = 0.28f;
		}
	}
	else if (type == WeatherType::Sparkle)
	{
		m_phase = WeatherPhase::Steady;
		m_targetCount = m_maxCount;
		m_delay = 0;
	}

	// Overcast dim/veil: kick early so day darkening is felt right away (Rain/Snow/Overcast).
	if (TypeWantsOvercast(type) && m_overcastFade < 0.35f)
	{
		m_overcastFade = 0.35f;
	}

	SyncWeatherMusic();
}

void WeatherSystem::ClearWeather(bool gradual)
{
	if (!gradual || (m_type == WeatherType::Clear && m_phase == WeatherPhase::Idle))
	{
		FinishClear();
		return;
	}

	// Sparkle snaps off — particles never drain via storm ticks.
	if (m_type == WeatherType::Sparkle)
	{
		FinishClear();
		return;
	}

	if (m_type == WeatherType::Fog)
	{
		m_fogWasActive = true;
		m_phase = WeatherPhase::Stopping;
		m_remainingMinutes = 0;
		return;
	}

	// Rain/Snow/Overcast/Cloudy: stop new spawns, let precip finish falling (sped up),
	// and let edge clouds expire quickly — never snap-clear clouds.
	// Sky fluff shortens too; Clear ambient may respawn light fluff after FinishClear.
	m_delay = 0;
	m_targetCount = 0;
	ShortenEdgeCloudLives(kEdgeCloudFadeOutLife);
	ShortenSkyCloudLives(kEdgeCloudFadeOutLife);
	m_phase = WeatherPhase::Stopping;
	m_remainingMinutes = 0;
}

void WeatherSystem::TryStartPending()
{
	if (!m_pending.active)
	{
		return;
	}
	if (!VisualEffectsCleared())
	{
		return;
	}

	PendingWeather p = m_pending;
	m_pending = {};
	ApplyType(p.type, p.durationMinutes, p.fromEgg, p.eggOrigin, p.eggObjectId, p.intensity);
}

void WeatherSystem::FinishClear()
{
	StopWeatherMusicIfPlaying();
	m_type = WeatherType::Clear;
	m_phase = WeatherPhase::Idle;
	m_remainingMinutes = 0;
	m_hasEggOrigin = false;
	m_eggObjectId = -1;
	m_targetCount = 0;
	m_bursts = 0;
	m_delay = 0;
	m_stormFlag = 0;
	ConfigureEffectParams(WeatherType::Clear, WeatherIntensity::Medium);
	ClearParticles();
	ClearEdgeClouds();
	// Keep high-band sky fluff into Clear; ambient spawn maintains a light layer.
	m_flashTimer = 0;

	// Keep fog/overcast blends decaying via UpdateBlendFades; then start pending.
	TryStartPending();
}

void WeatherSystem::ClearParticles()
{
	for (Particle& p : m_particles)
	{
		p = Particle{};
	}
}

void WeatherSystem::ClearEdgeClouds()
{
	for (EdgeCloud& c : m_edgeClouds)
	{
		c = EdgeCloud{};
	}
}

void WeatherSystem::ClearSkyClouds()
{
	for (SkyCloud& c : m_skyClouds)
	{
		c = SkyCloud{};
	}
}

void WeatherSystem::ShortenEdgeCloudLives(float maxLifeSeconds)
{
	for (EdgeCloud& c : m_edgeClouds)
	{
		if (c.active && c.life > maxLifeSeconds)
		{
			c.life = maxLifeSeconds;
		}
	}
}

void WeatherSystem::ShortenSkyCloudLives(float maxLifeSeconds)
{
	for (SkyCloud& c : m_skyClouds)
	{
		if (c.active && c.life > maxLifeSeconds)
		{
			c.life = maxLifeSeconds;
		}
	}
}

void WeatherSystem::RetargetSkyCloudVelocities()
{
	const float use = SkyCloudWindWorldSpeed();
	for (SkyCloud& c : m_skyClouds)
	{
		if (!c.active)
		{
			continue;
		}
		if (use < 0.01f)
		{
			c.vx = 0.0f;
			c.vz = 0.0f;
			continue;
		}
		const float jitter = static_cast<float>(GetRandomValue(0, 20)) / 10.0f;
		c.vx = WindUnitWX() * (use + jitter);
		c.vz = WindUnitWZ() * (use + jitter);
	}
}

void WeatherSystem::CheckEggDistanceCancel(Vector3 avatarPos, float maxDistanceTiles)
{
	// Manual picker/Lua weather: drop override once avatar walks away so eggs can hatch again.
	if (m_manualOverride)
	{
		const float mdx = avatarPos.x - m_manualOrigin.x;
		const float mdz = avatarPos.z - m_manualOrigin.z;
		if (std::sqrt(mdx * mdx + mdz * mdz) > maxDistanceTiles)
		{
			m_manualOverride = false;
		}
		return; // never cancel weather for egg distance while manual owns it
	}

	if (!m_hasEggOrigin || m_type == WeatherType::Clear)
	{
		return;
	}

	const float dx = avatarPos.x - m_eggOrigin.x;
	const float dz = avatarPos.z - m_eggOrigin.z;
	const float dist = std::sqrt(dx * dx + dz * dz);
	if (dist > maxDistanceTiles)
	{
		// Preserve a non-egg pending override (e.g. picker queued during egg weather).
		if (m_pending.active && !m_pending.fromEgg)
		{
			if (!IsFadingOut())
			{
				ClearWeather(true);
			}
			return;
		}
		m_pending = {};
		ClearWeather(true);
	}
}

bool WeatherSystem::EffectsEnabled() const
{
	if (!g_Engine)
	{
		return true;
	}
	return g_Engine->m_EngineConfig.GetNumber("weather_effects") >= 0.5f;
}

bool WeatherSystem::IsAvatarSheltered() const
{
	if (g_dungeonViewActive)
	{
		return true;
	}
	if (!g_pathfindingSystem || !g_Player)
	{
		return false;
	}
	U7Object* avatar = g_Player->GetAvatarObject();
	if (!avatar)
	{
		return false;
	}
	const int ax = static_cast<int>(std::floor(avatar->m_Pos.x));
	const int az = static_cast<int>(std::floor(avatar->m_Pos.z));
	return g_pathfindingSystem->IsInteriorTile(ax, az);
}

bool WeatherSystem::WantsOvercastPalette() const
{
	return m_overcastFade > 0.01f;
}

bool WeatherSystem::WantsFogPalette() const
{
	return m_fogFade > 0.01f;
}

bool WeatherSystem::WantsCloudSprites() const
{
	return m_type == WeatherType::Overcast
		|| m_type == WeatherType::Cloudy
		|| m_type == WeatherType::Rain
		|| m_type == WeatherType::Snow
		|| CountActiveEdgeClouds() > 0;
}

bool WeatherSystem::WantsOpenSky() const
{
	// Sky backdrop (clear color + dome/panel + fluff). Still draw when the avatar
	// is under a building roof so FP views through doors/windows show outdoor sky.
	// Dungeons stay black (no exterior sky). Precip/edge/flash use IsAvatarSheltered.
	return EffectsEnabled() && !g_dungeonViewActive;
}

bool WeatherSystem::WantsSkyFluff() const
{
	if (!WantsOpenSky())
	{
		return false;
	}
	// Clear gets light high fluff (no ground shadows). Storm types denser.
	return m_type == WeatherType::Clear
		|| m_type == WeatherType::Overcast
		|| m_type == WeatherType::Cloudy
		|| m_type == WeatherType::Rain
		|| m_type == WeatherType::Snow
		|| m_type == WeatherType::Fog
		|| CountActiveSkyClouds() > 0;
}

bool WeatherSystem::ShouldDrawPrecipitation() const
{
	if (!EffectsEnabled() || IsAvatarSheltered())
	{
		return false;
	}
	return m_type == WeatherType::Rain || m_type == WeatherType::Snow
		|| ((m_type == WeatherType::Clear || IsFadingOut())
			&& CountActiveParticles() > 0 && m_fallSpeed > 0.0f);
}

int WeatherSystem::CountActiveParticles() const
{
	int n = 0;
	for (const Particle& p : m_particles)
	{
		if (p.active)
		{
			++n;
		}
	}
	return n;
}

int WeatherSystem::CountActiveEdgeClouds() const
{
	int n = 0;
	for (const EdgeCloud& c : m_edgeClouds)
	{
		if (c.active)
		{
			++n;
		}
	}
	return n;
}

int WeatherSystem::CountActiveSkyClouds() const
{
	int n = 0;
	for (const SkyCloud& c : m_skyClouds)
	{
		if (c.active)
		{
			++n;
		}
	}
	return n;
}

bool WeatherSystem::VisualEffectsCleared() const
{
	// Blend fades (fog/overcast) may still drain — pending weather is allowed to crossfade.
	// Sky fluff is allowed to persist into Clear and does not block pending handoff.
	return CountActiveParticles() == 0
		&& CountActiveEdgeClouds() == 0;
}

void WeatherSystem::TryAddParticle()
{
	if (m_type != WeatherType::Sparkle)
	{
		if (!SpawnsPrecipParticles() || m_fallSpeed <= 0.0f)
		{
			return;
		}
	}

	const int active = CountActiveParticles();
	if (active >= m_targetCount || active >= m_maxCount || m_maxCount <= 0)
	{
		return;
	}

	int freeIndex = -1;
	for (int i = 0; i < static_cast<int>(m_particles.size()); ++i)
	{
		if (!m_particles[i].active)
		{
			freeIndex = i;
			break;
		}
	}
	if (freeIndex < 0)
	{
		return;
	}

	Particle& p = m_particles[freeIndex];
	p.active = true;
	p.splash = 0;
	p.animTimer = 0;
	p.forward = (GetRandomValue(0, 1) == 1);

	if (m_type == WeatherType::Sparkle)
	{
		p.x = static_cast<float>(GetRandomValue(0, CanvasWidth() - 20));
		p.y = static_cast<float>(GetRandomValue(0, CanvasHeight() - 20));
		p.endY = p.y;
		p.frame = m_firstFrame + GetRandomValue(0, std::max(0, m_frameCount - 1));
	}
	else
	{
		p.x = static_cast<float>(GetRandomValue(-40, CanvasWidth() + 40));
		p.y = static_cast<float>(GetRandomValue(-40, 20));
		p.endY = static_cast<float>(GetRandomValue(120, CanvasHeight() + 20));
		p.frame = 0;
	}
}

void WeatherSystem::TrySpawnEdgeBurst(Camera camera)
{
	// Keep spawning while sheltered — outdoor weather continues; Draw hides it indoors.
	if (m_delay == 0 || !WantsCloudSprites())
	{
		return;
	}
	if (IsFadingOut())
	{
		return;
	}

	int chance = 75;
	if (m_phase == WeatherPhase::Burst)
	{
		chance = m_delay;
	}
	else if (m_phase == WeatherPhase::Stopping)
	{
		chance = 9999;
	}

	if (GetRandomValue(0, std::max(1, chance) - 1) != 0)
	{
		return;
	}

	const int count = GetRandomValue(1, 3);
	const auto& clouds = g_spriteTable[kCloudSpriteShape];
	if (clouds.empty())
	{
		++m_bursts;
		return;
	}

	const float speed = CloudWindWorldSpeed() + static_cast<float>(GetRandomValue(0, 30)) / 10.0f;
	const float wx = WindUnitWX();
	const float wz = WindUnitWZ();
	const float vx = wx * speed;
	const float vz = wz * speed;

	const Vector3 center = camera.target;
	const float spawnDist = 28.0f + static_cast<float>(GetRandomValue(0, 12));
	// Incoming side = opposite travel direction.
	const float inX = center.x - wx * spawnDist;
	const float inZ = center.z - wz * spawnDist;
	// Sit near ground — these are cloud *shadows* on the terrain, not sky billboards.
	const float baseY = 0.12f;

	for (int n = 0; n < count; ++n)
	{
		int slot = -1;
		for (int i = 0; i < static_cast<int>(m_edgeClouds.size()); ++i)
		{
			if (!m_edgeClouds[i].active)
			{
				slot = i;
				break;
			}
		}
		if (slot < 0)
		{
			break;
		}

		const float lateral = static_cast<float>(GetRandomValue(-14, 14));
		// Perpendicular in XZ: (-vz, vx) normalized-ish.
		float px = -vz;
		float pz = vx;
		const float plen = std::sqrt(px * px + pz * pz);
		if (plen > 0.01f)
		{
			px = px / plen * lateral;
			pz = pz / plen * lateral;
		}
		else
		{
			px = lateral;
			pz = 0;
		}

		EdgeCloud& c = m_edgeClouds[slot];
		c.active = true;
		c.frame = GetRandomValue(0, static_cast<int>(clouds.size()) - 1);
		c.vx = vx;
		c.vz = vz;
		c.life = 10.0f + static_cast<float>(GetRandomValue(0, 50)) / 10.0f;
		c.worldX = inX + px;
		c.worldZ = inZ + pz;
		c.worldY = baseY + static_cast<float>(GetRandomValue(0, 8)) / 100.0f;
	}

	++m_bursts;
}

void WeatherSystem::UpdateEdgeClouds(float dt, Camera camera)
{
	const Vector3 center = camera.target;
	const float wx = WindUnitWX();
	const float wz = WindUnitWZ();
	for (EdgeCloud& c : m_edgeClouds)
	{
		if (!c.active)
		{
			continue;
		}
		// Re-aim along continuous wind yaw; keep each cloud's speed magnitude.
		float mag = std::sqrt(c.vx * c.vx + c.vz * c.vz);
		if (mag < 0.1f)
		{
			mag = CloudWindWorldSpeed();
		}
		c.vx = wx * mag;
		c.vz = wz * mag;
		c.worldX += c.vx * dt;
		c.worldZ += c.vz * dt;
		c.life -= dt;
		const float dx = c.worldX - center.x;
		const float dz = c.worldZ - center.z;
		const float dist = std::sqrt(dx * dx + dz * dz);
		if (c.life <= 0.0f || dist > 80.0f)
		{
			c.active = false;
		}
	}
}

void WeatherSystem::TrySpawnSkyCloud(Camera camera, bool clearAmbient)
{
	if (!WantsSkyFluff() || IsFadingOut())
	{
		return;
	}
	if (clearAmbient && m_type != WeatherType::Clear)
	{
		return;
	}
	if (!clearAmbient && m_type == WeatherType::Clear)
	{
		return;
	}

	const auto& clouds = g_spriteTable[kCloudSpriteShape];
	if (clouds.empty())
	{
		return;
	}

	const int active = CountActiveSkyClouds();
	const int softCap = clearAmbient ? 4 : kMaxSkyClouds;
	if (active >= softCap)
	{
		return;
	}

	int slot = -1;
	for (int i = 0; i < static_cast<int>(m_skyClouds.size()); ++i)
	{
		if (!m_skyClouds[i].active)
		{
			slot = i;
			break;
		}
	}
	if (slot < 0)
	{
		return;
	}

	const float wx = WindUnitWX();
	const float wz = WindUnitWZ();
	const float speed = SkyCloudWindWorldSpeed()
		+ ((m_windSpeed == WeatherWindSpeed::Off)
			? 0.0f
			: static_cast<float>(GetRandomValue(0, 25)) / 10.0f);
	const Vector3 center = camera.target;
	const float spawnDist = 32.0f + static_cast<float>(GetRandomValue(0, 18));
	const float inX = center.x - wx * spawnDist;
	const float inZ = center.z - wz * spawnDist;
	const float lateral = static_cast<float>(GetRandomValue(-18, 18));
	float px = -wz;
	float pz = wx;
	const float plen = std::sqrt(px * px + pz * pz);
	if (plen > 0.01f)
	{
		px = px / plen * lateral;
		pz = pz / plen * lateral;
	}
	else
	{
		px = lateral;
		pz = 0.0f;
	}

	const float heightT = static_cast<float>(GetRandomValue(0, 100)) / 100.0f;
	SkyCloud& c = m_skyClouds[slot];
	c.active = true;
	c.frame = GetRandomValue(0, static_cast<int>(clouds.size()) - 1);
	c.vx = wx * speed;
	c.vz = wz * speed;
	c.life = clearAmbient
		? (18.0f + static_cast<float>(GetRandomValue(0, 80)) / 10.0f)
		: (12.0f + static_cast<float>(GetRandomValue(0, 60)) / 10.0f);
	c.maxLife = c.life;
	c.worldX = inX + px;
	c.worldZ = inZ + pz;
	c.worldY = kSkyCloudBaseY + heightT * kSkyCloudYSpan;
	c.size = 9.0f + static_cast<float>(GetRandomValue(0, 70)) / 10.0f;
	c.alpha = clearAmbient ? 0.35f : (0.50f + static_cast<float>(GetRandomValue(0, 25)) / 100.0f);
}

void WeatherSystem::UpdateSkyClouds(float dt, Camera camera)
{
	const Vector3 center = camera.target;
	const float wx = WindUnitWX();
	const float wz = WindUnitWZ();
	const float baseSpeed = SkyCloudWindWorldSpeed();
	for (SkyCloud& c : m_skyClouds)
	{
		if (!c.active)
		{
			continue;
		}
		if (baseSpeed < 0.01f)
		{
			c.vx = 0.0f;
			c.vz = 0.0f;
		}
		else
		{
			float mag = std::sqrt(c.vx * c.vx + c.vz * c.vz);
			if (mag < 0.1f)
			{
				mag = baseSpeed;
			}
			c.vx = wx * mag;
			c.vz = wz * mag;
		}
		c.worldX += c.vx * dt;
		c.worldZ += c.vz * dt;
		c.life -= dt;
		const float dx = c.worldX - center.x;
		const float dz = c.worldZ - center.z;
		const float dist = std::sqrt(dx * dx + dz * dz);
		if (c.life <= 0.0f || dist > 95.0f)
		{
			c.active = false;
		}
	}
}

void WeatherSystem::UpdateStormTick()
{
	if (m_type == WeatherType::Clear || m_type == WeatherType::Fog || m_type == WeatherType::Sparkle)
	{
		return;
	}

	switch (m_phase)
	{
	case WeatherPhase::Burst:
		if (!(m_bursts < 3 && m_delay != 0))
		{
			m_phase = WeatherPhase::Ramping;
		}
		break;
	case WeatherPhase::Ramping:
		if (m_targetCount >= m_maxCount)
		{
			m_phase = WeatherPhase::Steady;
		}
		else if (SpawnsPrecipParticles())
		{
			++m_targetCount;
		}
		else
		{
			m_phase = WeatherPhase::Steady;
		}
		break;
	case WeatherPhase::Steady:
		break;
	case WeatherPhase::Stopping:
		m_delay = 0;
		// Drain targetCount quickly so we don't linger in Stopping for Heavy storms.
		if (m_targetCount <= 0)
		{
			m_phase = WeatherPhase::Finishing;
		}
		else
		{
			m_targetCount = std::max(0, m_targetCount - 20);
		}
		break;
	case WeatherPhase::Finishing:
		if (CountActiveParticles() <= 0 && CountActiveEdgeClouds() <= 0)
		{
			FinishClear();
			return;
		}
		break;
	default:
		break;
	}

	if (SpawnsPrecipParticles()
		&& (m_phase == WeatherPhase::Burst || m_phase == WeatherPhase::Ramping
			|| m_phase == WeatherPhase::Steady))
	{
		int newParticles = GetRandomValue(1, 12);
		while (newParticles > 0 && CountActiveParticles() < m_targetCount)
		{
			TryAddParticle();
			--newParticles;
		}
	}

	if (m_delay != 0 && m_hasCamera && WantsCloudSprites() && !IsFadingOut())
	{
		TrySpawnEdgeBurst(m_lastCamera);
	}

	// Storm sky fluff — denser than Clear ambient (spawned from Update).
	if (m_hasCamera && WantsSkyFluff() && !IsFadingOut() && m_type != WeatherType::Clear)
	{
		if (GetRandomValue(0, 4) == 0)
		{
			TrySpawnSkyCloud(m_lastCamera, false);
		}
	}
}

void WeatherSystem::UpdateParticles(float dt)
{
	constexpr float kSparkleFrameSeconds = 0.08f;
	const int sparkleLast = m_firstFrame + m_frameCount - 1;

	for (Particle& p : m_particles)
	{
		if (!p.active)
		{
			continue;
		}

		// Safety: non-sparkle zero-speed orphans (Overcast leftover).
		if (m_type != WeatherType::Sparkle && m_fallSpeed <= 0.0f && p.splash <= 0.0f)
		{
			p.active = false;
			continue;
		}

		if (p.splash > 0)
		{
			p.splash -= dt * 12.0f;
			if (p.splash <= 0)
			{
				p.active = false;
			}
			continue;
		}

		if (m_type == WeatherType::Sparkle && m_fallSpeed <= 0.0f)
		{
			p.animTimer += dt;
			while (p.animTimer >= kSparkleFrameSeconds)
			{
				p.animTimer -= kSparkleFrameSeconds;
				if (p.forward)
				{
					++p.frame;
					if (p.frame >= sparkleLast)
					{
						p.frame = sparkleLast;
						p.forward = false;
						p.x = static_cast<float>(GetRandomValue(0, CanvasWidth() - 20));
						p.y = static_cast<float>(GetRandomValue(0, CanvasHeight() - 20));
						p.frame = m_firstFrame + GetRandomValue(0, std::max(0, m_frameCount - 1));
						p.forward = (GetRandomValue(0, 1) == 1);
					}
				}
				else
				{
					--p.frame;
					if (p.frame <= m_firstFrame)
					{
						p.frame = m_firstFrame;
						p.forward = true;
					}
				}
			}
			continue;
		}

		const float fallMul = IsFadingOut() ? kPrecipFadeOutFallMul : 1.0f;
		p.y += m_fallSpeed * fallMul * dt;
		// Screen-space wind drift: project world wind through the camera so streaks
		// travel the same way edge-cloud shadows move on screen (and match flags).
		if (WantsWindEffects() && m_fallSpeed > 0.0f)
		{
			const float drift = PrecipWindDriftPixels() * dt;
			float dx = 0.0f;
			float dy = 0.0f;
			if (m_hasCamera)
			{
				const Vector3 origin = m_lastCamera.target;
				const Vector3 tip = {
					origin.x + WindUnitWX(),
					origin.y,
					origin.z + WindUnitWZ()
				};
				const Vector2 s0 = GetWorldToScreen(origin, m_lastCamera);
				const Vector2 s1 = GetWorldToScreen(tip, m_lastCamera);
				dx = s1.x - s0.x;
				dy = s1.y - s0.y;
				extern float g_DrawScale;
				if (g_DrawScale > 0.0f)
				{
					dx /= g_DrawScale;
					dy /= g_DrawScale;
				}
				const float len = std::sqrt(dx * dx + dy * dy);
				if (len > 0.01f)
				{
					dx /= len;
					dy /= len;
				}
				else
				{
					dx = 1.0f;
					dy = 0.0f;
				}
			}
			else
			{
				// No camera yet — crude fallback (same basis as before).
				dx = -(WindUnitWX() * 0.75f - WindUnitWZ() * 0.35f);
				dy = 0.0f;
			}
			p.x += dx * drift;
			p.y += dy * drift;
			if (p.x < -40.0f)
			{
				p.x += CanvasWidth() + 60.0f;
			}
			else if (p.x > CanvasWidth() + 20.0f)
			{
				p.x -= CanvasWidth() + 60.0f;
			}
		}
		if (m_frameCount > 0)
		{
			p.frame = (p.frame + 1) % m_frameCount;
		}

		if (p.y >= p.endY)
		{
			// Skip splash during fade-out so precip clears faster for pending weather.
			if (m_useSplashes && m_splashFrames > 0 && !IsFadingOut())
			{
				p.splash = static_cast<float>(m_splashFrames);
			}
			else
			{
				p.active = false;
			}
		}
	}
}

void WeatherSystem::UpdateBlendFades(float dt)
{
	const bool fogOn = (m_type == WeatherType::Fog && !IsFadingOut());
	const float fogTarget = fogOn ? 1.0f : 0.0f;
	if (fogOn)
	{
		m_fogWasActive = true;
	}
	const float fogStep = dt / kFogFadeSeconds;
	if (m_fogFade < fogTarget)
	{
		m_fogFade = std::min(fogTarget, m_fogFade + fogStep);
	}
	else if (m_fogFade > fogTarget)
	{
		m_fogFade = std::max(fogTarget, m_fogFade - fogStep);
	}
	if (m_fogFade < 0.01f)
	{
		m_fogFade = 0;
		if (!fogOn)
		{
			m_fogWasActive = false;
		}
	}

	// Smooth Light/Medium/Heavy fog density (veil + dim) — no instant snaps.
	{
		const float intenTarget = (fogOn || m_fogFade > 0.01f)
			? FogIntensityScale(m_intensity)
			: 1.0f;
		const float intenStep = dt / kFogIntensityBlendSeconds;
		if (m_fogIntensityScale < intenTarget)
		{
			m_fogIntensityScale = std::min(intenTarget, m_fogIntensityScale + intenStep);
		}
		else if (m_fogIntensityScale > intenTarget)
		{
			m_fogIntensityScale = std::max(intenTarget, m_fogIntensityScale - intenStep);
		}
	}

	const bool overOn = TypeWantsOvercast(m_type) && !IsFadingOut() && m_type != WeatherType::Clear;
	const float overTarget = overOn ? 1.0f : 0.0f;
	const float overStep = dt / kOvercastFadeSeconds;
	if (m_overcastFade < overTarget)
	{
		m_overcastFade = std::min(overTarget, m_overcastFade + overStep);
	}
	else if (m_overcastFade > overTarget)
	{
		m_overcastFade = std::max(overTarget, m_overcastFade - overStep);
	}
	if (m_overcastFade < 0.01f)
	{
		m_overcastFade = 0;
	}

	// Fog-only stop: finish when veil drained.
	if (m_type == WeatherType::Fog && IsFadingOut() && m_fogFade < 0.02f)
	{
		FinishClear();
	}
	else if (m_type == WeatherType::Clear && m_phase == WeatherPhase::Idle && m_pending.active)
	{
		TryStartPending();
	}
}

void WeatherSystem::Update(float dt)
{
	// Count this down before the clear-weather return, or the flash stays on.
	if (m_usecodeLightningFlash)
	{
		if (m_flashTimer > 0.0f)
			m_flashTimer -= dt;
		if (m_flashTimer <= 0.0f)
		{
			m_flashTimer = 0.0f;
			m_usecodeLightningFlash = false;
		}
	}

	UpdateWindYaw(dt);
	UpdateBlendFades(dt);
	UpdateFlagCloth(dt);

	// Phase F: cinematic clock is real dt (independent of Britannia tDays / pause semantics).
	if (m_orreryAnimActive)
	{
		m_orreryAnimElapsed += dt;
	}

	// Weather 10.4 D: shooting stars — real-time dt (not game minutes).
	{
		int activeCount = 0;
		for (int i = 0; i < kShootingStarSlots; ++i)
		{
			ShootingStar& s = m_shootingStars[i];
			if (!s.active)
			{
				continue;
			}
			s.life += dt;
			if (s.life >= s.duration)
			{
				s.active = false;
				continue;
			}
			s.dir = Vector3Normalize(Vector3Add(s.dir, Vector3Scale(s.vel, dt)));
			// Re-orthonormalize velocity into tangent plane.
			const float radial = Vector3DotProduct(s.vel, s.dir);
			s.vel = Vector3Subtract(s.vel, Vector3Scale(s.dir, radial));
			++activeCount;
		}

		const bool canSpawn = EffectsEnabled() && WantsOpenSky() && !IsAvatarSheltered()
			&& SkyDayAmount() < 0.22f && m_overcastFade < 0.55f
			&& activeCount < kShootingStarSlots;
		if (canSpawn)
		{
			m_shootingStarSpawnTimer -= dt;
			if (m_shootingStarSpawnTimer <= 0.0f)
			{
				const float meanGap = kShootingStarDefaultMeanSeconds / m_shootingStarRateScale;
				m_shootingStarSpawnTimer = meanGap * (0.55f + 0.90f * (GetRandomValue(0, 1000) / 1000.0f));
				for (int i = 0; i < kShootingStarSlots; ++i)
				{
					if (m_shootingStars[i].active)
					{
						continue;
					}
					// Random sky direction biased above horizon.
					const float az = static_cast<float>(GetRandomValue(0, 359));
					const float el = 12.0f + 0.01f * static_cast<float>(GetRandomValue(0, 5500));
					Vector3 dir = SkyDirFromAzEl(az, el);
					Vector3 pole = CelestialPoleAxis();
					Vector3 tang = Vector3CrossProduct(pole, dir);
					if (Vector3LengthSqr(tang) < 1.0e-6f)
					{
						tang = Vector3CrossProduct(Vector3{ 1.0f, 0.0f, 0.0f }, dir);
					}
					tang = Vector3Normalize(tang);
					// Mix a bit of "down" along sky so streak falls slightly.
					Vector3 down = Vector3Normalize(Vector3CrossProduct(dir, tang));
					Vector3 vel = Vector3Normalize(Vector3Add(tang, Vector3Scale(down, 0.35f)));
					const float speed = DegToRad(18.0f + 0.01f * static_cast<float>(GetRandomValue(0, 2200)));
					ShootingStar& s = m_shootingStars[i];
					s.active = true;
					s.dir = dir;
					s.vel = Vector3Scale(vel, speed);
					s.life = 0.0f;
					s.duration = 0.55f + 0.001f * static_cast<float>(GetRandomValue(0, 700));
					s.bright = false;
					break;
				}
			}
		}
		else if (!canSpawn)
		{
			m_shootingStarSpawnTimer = std::min(m_shootingStarSpawnTimer,
				kShootingStarDefaultMeanSeconds * 0.5f);
		}
	}

	if (!EffectsEnabled())
	{
		return;
	}

	if (m_hasCamera)
	{
		UpdateEdgeClouds(dt, m_lastCamera);
		UpdateSkyClouds(dt, m_lastCamera);

		// Clear / Fog ambient high fluff (no ground shadows for Clear).
		if (WantsSkyFluff() && !IsFadingOut()
			&& (m_type == WeatherType::Clear || m_type == WeatherType::Fog)
			&& (m_phase == WeatherPhase::Idle || m_phase == WeatherPhase::Steady
				|| m_phase == WeatherPhase::Ramping || m_phase == WeatherPhase::Burst))
		{
			m_skySpawnAccumulator += dt;
			const float interval = (m_type == WeatherType::Fog) ? 1.4f : 2.2f;
			if (m_skySpawnAccumulator >= interval)
			{
				m_skySpawnAccumulator = 0.0f;
				if (GetRandomValue(0, 2) == 0)
				{
					TrySpawnSkyCloud(m_lastCamera, m_type == WeatherType::Clear);
				}
			}
		}
	}

	if (m_type == WeatherType::Clear && m_phase == WeatherPhase::Idle)
	{
		return;
	}

	if (m_type == WeatherType::Sparkle)
	{
		if (IsFadingOut())
		{
			FinishClear();
			return;
		}
		if (m_phase == WeatherPhase::Steady)
		{
			m_spawnAccumulator += dt * static_cast<float>(m_maxCount) * 0.35f;
			while (m_spawnAccumulator >= 1.0f)
			{
				m_spawnAccumulator -= 1.0f;
				m_targetCount = m_maxCount;
				TryAddParticle();
			}
		}
		UpdateParticles(dt);
		return;
	}

	if (m_type == WeatherType::Fog)
	{
		return;
	}

	m_weatherTickAccum += dt;
	while (m_weatherTickAccum >= kWeatherTickSeconds)
	{
		m_weatherTickAccum -= kWeatherTickSeconds;
		UpdateStormTick();
		if (m_type == WeatherType::Clear && m_phase == WeatherPhase::Idle)
		{
			break;
		}
	}

	UpdateParticles(dt);

	// Exult Lightning_effect: flash+SFX 62 when not in dungeon (no day/night gate).
	// U7R: suppress in dungeon only; night storms may thunder.
	if (m_type == WeatherType::Rain && !g_dungeonViewActive && !IsFadingOut()
		&& !m_usecodeLightningFlash)
	{
		if (m_flashTimer > 0)
		{
			m_flashTimer -= dt;
		}
		else
		{
			m_flashCooldown -= dt;
			if (m_flashCooldown <= 0)
			{
				if (GetRandomValue(0, 100) < 8)
				{
					m_flashTimer = kFlashDuration;
					if (g_SoundSystem)
					{
						g_SoundSystem->PlaySound(BuildU7SfxPath(62));
					}
				}
				m_flashCooldown = GetRandomValue(15, 45) / 10.0f;
			}
		}
	}
	else if (!m_usecodeLightningFlash
		&& (m_type != WeatherType::Rain || g_dungeonViewActive))
	{
		m_flashTimer = 0;
	}
}

void WeatherSystem::ApplyLightingModifiers(Color& dayNightColor, bool isDay) const
{
	// Usecode lightning() whites the world even indoors and in dungeons.
	// Storm flashes still stop at the shelter check below.
	if (m_usecodeLightningFlash && m_flashTimer > 0.0f)
	{
		dayNightColor = { 255, 255, 255, 255 };
		return;
	}

	if (!EffectsEnabled() || IsAvatarSheltered())
	{
		return;
	}

	// Overcast dim is a daytime sky look; fog applies day or night so Fog picker is visible.
	// Rain/Snow intensity (and Overcast/Cloudy via current m_intensity) scales how dark it gets.
	if (isDay && m_overcastFade > 0.01f)
	{
		const float t = m_overcastFade;
		const float floor = OvercastDimMultiplier(m_intensity);
		const float dim = 1.0f - (1.0f - floor) * t;
		dayNightColor.r = static_cast<unsigned char>(dayNightColor.r * dim);
		dayNightColor.g = static_cast<unsigned char>(dayNightColor.g * dim);
		dayNightColor.b = static_cast<unsigned char>(dayNightColor.b * dim);
	}

	if (m_fogFade > 0.01f)
	{
		const float t = m_fogFade * m_fogIntensityScale;
		const float dimR = 1.0f - (1.0f - kFogDimR) * std::min(1.0f, t);
		const float dimG = 1.0f - (1.0f - kFogDimG) * std::min(1.0f, t);
		const float dimB = 1.0f - (1.0f - kFogDimB) * std::min(1.0f, t);
		dayNightColor.r = static_cast<unsigned char>(dayNightColor.r * dimR);
		dayNightColor.g = static_cast<unsigned char>(dayNightColor.g * dimG);
		dayNightColor.b = static_cast<unsigned char>(dayNightColor.b * dimB);
	}

	// Flash may fire at night too (Exult); still skip when sheltered so indoor view stays calm.
	if (m_flashTimer > 0)
	{
		dayNightColor = { 255, 255, 255, 255 };
	}
}

void WeatherSystem::GetSkyGradientColors(Color& zenith, Color& mid, Color& horizon) const
{
	// Base sky stops — day blue vs night indigo. Lerp by continuous dayAmount so
	// dusk/dawn windows match MainState via GetDayNightAmount (no g_isDay snap).
	// Do NOT multiply stops by g_dayNightColor RGB: that already includes
	// ApplyLightingModifiers (overcast/fog) and would double-dim.
	const Color dayZenith = { 70, 125, 205, 255 };
	const Color dayMid = { 130, 175, 220, 255 };
	const Color dayHorizon = { 175, 200, 225, 255 };
	const Color nightZenith = { 6, 8, 22, 255 };
	const Color nightMid = { 14, 18, 40, 255 };
	const Color nightHorizon = { 24, 28, 50, 255 };

	const float dayAmount = SkyDayAmount();
	zenith = LerpSkyColor(nightZenith, dayZenith, dayAmount);
	mid = LerpSkyColor(nightMid, dayMid, dayAmount);
	horizon = LerpSkyColor(nightHorizon, dayHorizon, dayAmount);

	// Overcast darkening scaled by dayAmount (fades out at night) — not gated on g_isDay.
	if (m_overcastFade > 0.01f && dayAmount > 0.01f)
	{
		const float floor = OvercastDimMultiplier(m_intensity);
		const float dim = 1.0f - (1.0f - floor) * m_overcastFade * dayAmount;
		zenith = ScaleSkyColor(zenith, dim * 0.92f);
		mid = ScaleSkyColor(mid, dim);
		horizon = ScaleSkyColor(horizon, dim * 1.02f);
	}

	// FP is inside fog — pull sky toward the veil tone.
	if (m_fogFade > 0.01f)
	{
		const float t = std::min(1.0f, m_fogFade * m_fogIntensityScale);
		const Color fogCol = { 220, 225, 230, 255 };
		zenith = LerpSkyColor(zenith, fogCol, t * 0.85f);
		mid = LerpSkyColor(mid, fogCol, t * 0.90f);
		horizon = LerpSkyColor(horizon, fogCol, t * 0.95f);
	}

	if (m_flashTimer > 0)
	{
		zenith = { 255, 255, 255, 255 };
		mid = { 255, 255, 255, 255 };
		horizon = { 240, 245, 255, 255 };
	}
}

Color WeatherSystem::GetSkyClearColor() const
{
	// Sky backdrop is first-person only; third-person keeps a black clear.
	if (!g_firstPersonEnabled || !WantsOpenSky())
	{
		return Color{ 0, 0, 0, 255 };
	}
	Color zenith{}, mid{}, horizon{};
	GetSkyGradientColors(zenith, mid, horizon);
	return horizon;
}

WeatherSystem::SkyAtmosphereState WeatherSystem::BuildSkyAtmosphereState() const
{
	SkyAtmosphereState atm{};
	atm.dayAmount = SkyDayAmount();
	// One seasonal day-circle per sky evaluation — shared by visual sun + both moons.
	const float hours = GetSmoothClockHours();
	const SunDayCircle sc = BuildSunDayCircle(SeasonalSunPeakElDeg());
	SunAzElFromClock(hours, sc, atm.sunAz, atm.sunEl);
	atm.sunDir = SkyDirFromAzEl(atm.sunAz, atm.sunEl);
	GetSkyGradientColors(atm.zenith, atm.mid, atm.horizon);
	atm.warmTint = Color{ 255, 145, 70, 255 };
	atm.overcastFade = std::clamp(m_overcastFade, 0.0f, 1.0f);

	// One lunar evaluation per frame — shared by sky scatter, softShade, and moon draw.
	MoonState tram{};
	MoonState fel{};
	EvaluateMoons(SunDirForMoonPlacement(hours, sc), tram, fel);
	atm.tramDir = tram.dir;
	atm.felDir = fel.dir;
	atm.tramIllum = tram.illumination;
	atm.felIllum = fel.illumination;
	atm.tramAltVis = tram.altitudeVis;
	atm.felAltVis = fel.altitudeVis;
	atm.tramElevDeg = tram.elevationDeg;
	atm.felElevDeg = fel.elevationDeg;
	atm.tramRadius = tram.radius;
	atm.felRadius = fel.radius;
	atm.moonsValid = true;
	return atm;
}

Color WeatherSystem::EvaluateSkyColor(Vector3 skyDirection, const SkyAtmosphereState& atm)
{
	const Vector3 dir = Vector3Normalize(skyDirection);
	const float viewEl = ElevationDegFromDir(dir);
	const float viewAz = AzimuthDegFromDir(dir);

	const Color base = SkyGradientColorAtElevationDeg(
		atm.zenith, atm.mid, atm.horizon, viewEl);

	const float wSolar = WarmSolarWeight(atm.sunEl);
	const float wHorizon = WarmHorizonWeight(viewEl);
	const float dAz = ShortestAzDeltaDeg(viewAz, atm.sunAz);
	const float cosLobe = std::max(0.0f, std::cos(DegToRad(dAz)));
	const float wDirection = cosLobe * cosLobe; // soft forward lobe
	const float wOvercast = 1.0f - 0.85f * atm.overcastFade;
	const float w = std::clamp(wSolar * wHorizon * wDirection * wOvercast, 0.0f, 1.0f);

	Color sky = LerpSkyColor(base, atm.warmTint, w);

	// Weather 10.4 closeout: subtle night lunar atmospheric wash (uses frame moon cache only).
	if (atm.moonsValid)
	{
		const float night = 1.0f - std::clamp(atm.dayAmount, 0.0f, 1.0f);
		const float clearGate = 1.0f - 0.90f * atm.overcastFade;
		if (night > 0.04f && clearGate > 0.05f)
		{
			constexpr float kMoonScatterMax = 0.11f;
			constexpr Color kMoonWash{ 185, 205, 255, 255 };
			auto moonWashWeight = [&](Vector3 moonDir, float illum, float altVis) -> float {
				if (illum < 0.04f || altVis < 0.02f)
				{
					return 0.0f;
				}
				const float cosAng = std::clamp(Vector3DotProduct(dir, moonDir), -1.0f, 1.0f);
				// Narrow directional lobe — discreet glance wash, not a second sun.
				const float lobe = cosAng > 0.0f ? (cosAng * cosAng * cosAng * cosAng) : 0.0f;
				return night * clearGate * illum * altVis * lobe * kMoonScatterMax;
			};
			const float wT = moonWashWeight(atm.tramDir, atm.tramIllum, atm.tramAltVis);
			const float wF = moonWashWeight(atm.felDir, atm.felIllum, atm.felAltVis) * 0.72f;
			const float wMoon = std::clamp(wT + wF, 0.0f, kMoonScatterMax);
			if (wMoon > 0.001f)
			{
				sky = LerpSkyColor(sky, kMoonWash, wMoon);
			}
		}
	}

	return sky;
}

void WeatherSystem::DrawSkyGradient(Camera camera) const
{
	Color zenith{}, mid{}, horizon{};
	GetSkyGradientColors(zenith, mid, horizon);

	// Camera-facing panel — used by Title / DrawGameWorldFrame (menu-safe).
	Vector3 forward = Vector3Subtract(camera.target, camera.position);
	if (Vector3LengthSqr(forward) < 0.0001f)
	{
		forward = { 0.0f, 0.0f, -1.0f };
	}
	else
	{
		forward = Vector3Normalize(forward);
	}

	Vector3 right = Vector3CrossProduct(forward, camera.up);
	if (Vector3LengthSqr(right) < 0.0001f)
	{
		right = Vector3CrossProduct(forward, Vector3{ 0.0f, 0.0f, 1.0f });
	}
	if (Vector3LengthSqr(right) < 0.0001f)
	{
		right = { 1.0f, 0.0f, 0.0f };
	}
	else
	{
		right = Vector3Normalize(right);
	}
	Vector3 up = Vector3Normalize(Vector3CrossProduct(right, forward));

	constexpr float kDist = 70.0f;
	constexpr float kHalfW = 110.0f;
	constexpr float kHalfH = 90.0f;
	const Vector3 center = Vector3Add(camera.position, Vector3Scale(forward, kDist));

	auto corner = [&](float u, float v) {
		return Vector3Add(center,
			Vector3Add(Vector3Scale(right, u * kHalfW), Vector3Scale(up, v * kHalfH)));
	};

	const Vector3 topL = corner(-1.0f, 1.0f);
	const Vector3 topR = corner(1.0f, 1.0f);
	const Vector3 midL = corner(-1.0f, 0.15f);
	const Vector3 midR = corner(1.0f, 0.15f);
	const Vector3 botL = corner(-1.0f, -1.0f);
	const Vector3 botR = corner(1.0f, -1.0f);

	rlDisableDepthTest();
	rlDisableDepthMask();
	rlBegin(RL_TRIANGLES);

	auto tri = [](Vector3 a, Color ca, Vector3 b, Color cb, Vector3 c, Color cc) {
		rlColor4ub(ca.r, ca.g, ca.b, 255);
		rlVertex3f(a.x, a.y, a.z);
		rlColor4ub(cb.r, cb.g, cb.b, 255);
		rlVertex3f(b.x, b.y, b.z);
		rlColor4ub(cc.r, cc.g, cc.b, 255);
		rlVertex3f(c.x, c.y, c.z);
	};

	tri(topL, zenith, topR, zenith, midR, mid);
	tri(topL, zenith, midR, mid, midL, mid);
	tri(midL, mid, midR, mid, botR, horizon);
	tri(midL, mid, botR, horizon, botL, horizon);

	rlEnd();
	rlColor4ub(255, 255, 255, 255);
	rlEnableDepthMask();
	rlEnableDepthTest();
}

void WeatherSystem::DrawSkyHemisphere(Camera camera, const SkyAtmosphereState& atm) const
{
	// Camera-centered dome with a skirt below the camera-horizontal equator so the
	// sky fills down to the terrain skyline (down-tilted U7R camera). MainState only.
	constexpr float kRadius = 120.0f;
	constexpr int kSlices = 24;
	constexpr int kStacks = 32;
	const float skirtRad = DegToRad(kSkySkirtDeg);
	const float latMin = -skirtRad;
	const float latMax = PI * 0.5f;
	const float latSpan = latMax - latMin;

	const Vector3 origin = camera.position;

	auto domePoint = [&](int slice, int stack) -> Vector3 {
		const float t = static_cast<float>(stack) / static_cast<float>(kStacks);
		const float lat = latMin + t * latSpan;
		const float lon = (static_cast<float>(slice) / static_cast<float>(kSlices)) * (2.0f * PI);
		const float cosLat = std::cos(lat);
		const float sinLat = std::sin(lat);
		return Vector3{
			origin.x + kRadius * cosLat * std::sin(lon),
			origin.y + kRadius * sinLat,
			origin.z + kRadius * cosLat * std::cos(lon)
		};
	};

	auto colorAtPoint = [&](const Vector3& worldPos) -> Color {
		return EvaluateSkyColor(Vector3Subtract(worldPos, origin), atm);
	};

	// Engine boot (Main.cpp) leaves backface culling OFF for the whole game.
	// Never rlEnableBackfaceCulling here — that made MainState 3D go black.
	rlDisableDepthTest();
	rlDisableDepthMask();
	rlDisableBackfaceCulling(); // idempotent with boot; do not re-enable after

	rlBegin(RL_TRIANGLES);
	for (int stack = 0; stack < kStacks; ++stack)
	{
		for (int slice = 0; slice < kSlices; ++slice)
		{
			const int sliceNext = (slice + 1) % kSlices;
			const Vector3 p00 = domePoint(slice, stack);
			const Vector3 p10 = domePoint(sliceNext, stack);
			const Vector3 p01 = domePoint(slice, stack + 1);
			const Vector3 p11 = domePoint(sliceNext, stack + 1);
			const Color c00 = colorAtPoint(p00);
			const Color c10 = colorAtPoint(p10);
			const Color c01 = colorAtPoint(p01);
			const Color c11 = colorAtPoint(p11);

			rlColor4ub(c00.r, c00.g, c00.b, 255);
			rlVertex3f(p00.x, p00.y, p00.z);
			rlColor4ub(c10.r, c10.g, c10.b, 255);
			rlVertex3f(p10.x, p10.y, p10.z);
			rlColor4ub(c11.r, c11.g, c11.b, 255);
			rlVertex3f(p11.x, p11.y, p11.z);

			rlColor4ub(c00.r, c00.g, c00.b, 255);
			rlVertex3f(p00.x, p00.y, p00.z);
			rlColor4ub(c11.r, c11.g, c11.b, 255);
			rlVertex3f(p11.x, p11.y, p11.z);
			rlColor4ub(c01.r, c01.g, c01.b, 255);
			rlVertex3f(p01.x, p01.y, p01.z);
		}
	}
	rlEnd();

	rlColor4ub(255, 255, 255, 255);
	rlDrawRenderBatchActive();
	rlEnableDepthMask();
	rlEnableDepthTest();
}

void WeatherSystem::LoadConstellations()
{
	m_constellations.clear();

	FilePathList files = LoadDirectoryFiles(kConstellationDir);
	std::vector<std::string> jsonPaths;
	jsonPaths.reserve(files.count);
	for (unsigned int i = 0; i < files.count; ++i)
	{
		const char* path = files.paths[i];
		if (path == nullptr)
		{
			continue;
		}
		std::string p(path);
		if (EndsWithJson(p) && !DirectoryExists(path))
		{
			jsonPaths.push_back(std::move(p));
		}
	}
	UnloadDirectoryFiles(files);
	std::sort(jsonPaths.begin(), jsonPaths.end());

	std::unordered_set<std::string> formationIds;
	for (const std::string& path : jsonPaths)
	{
		std::ifstream in(path);
		if (!in)
		{
			Log("Constellations: cannot open " + path);
			continue;
		}
		nlohmann::json j;
		try
		{
			in >> j;
		}
		catch (const std::exception& e)
		{
			Log(std::string("Constellations: parse error in ") + path + ": " + e.what());
			continue;
		}

		if (!j.is_object() || !j.contains("schema") || !j["schema"].is_string()
			|| j["schema"].get<std::string>() != kConstellationSchema)
		{
			Log("Constellations: skip " + path + " (schema must be " + std::string(kConstellationSchema) + ")");
			continue;
		}
		if (!j.contains("id") || !j["id"].is_string() || !j.contains("stars") || !j["stars"].is_array())
		{
			Log("Constellations: skip " + path + " (missing id or stars[])");
			continue;
		}

		ConstellationRuntime c;
		c.id = j["id"].get<std::string>();
		if (c.id.empty() || formationIds.count(c.id) != 0)
		{
			Log("Constellations: skip " + path + " (empty or duplicate formation id '" + c.id + "')");
			continue;
		}
		c.name = j.value("name", c.id);
		c.enabled = j.value("enabled", true);
		c.aspectRatio = 1.0f;
		if (j.contains("canvas") && j["canvas"].is_object() && j["canvas"].contains("aspect_ratio"))
		{
			c.aspectRatio = j["canvas"]["aspect_ratio"].get<float>();
		}
		if (!(c.aspectRatio > 0.0f) || !std::isfinite(c.aspectRatio))
		{
			Log("Constellations: skip " + path + " (invalid aspect_ratio)");
			continue;
		}
		c.centerRA = j.value("centerRA", 0.0f);
		c.centerDec = j.value("centerDec", 20.0f);
		c.rotationDeg = j.value("rotationDeg", 0.0f);
		c.scaleDeg = j.value("scaleDeg", 12.0f);
		c.mirrorX = j.value("mirrorX", false);
		if (j.contains("navigation") && j["navigation"].is_object()
			&& j["navigation"].contains("pole_star_id") && j["navigation"]["pole_star_id"].is_string())
		{
			c.poleStarId = j["navigation"]["pole_star_id"].get<std::string>();
		}

		std::unordered_set<std::string> starIds;
		bool starsOk = true;
		for (const auto& sj : j["stars"])
		{
			if (!sj.is_object() || !sj.contains("id") || !sj["id"].is_string())
			{
				Log("Constellations: skip " + path + " (star missing id)");
				starsOk = false;
				break;
			}
			ConstellationStarRuntime s;
			s.id = sj["id"].get<std::string>();
			if (s.id.empty() || starIds.count(s.id) != 0)
			{
				Log("Constellations: skip " + path + " (empty/duplicate star id '" + s.id + "')");
				starsOk = false;
				break;
			}
			starIds.insert(s.id);
			s.canvasX = sj.value("x", 0.5f);
			s.canvasY = sj.value("y", 0.5f);
			s.brightness = sj.value("brightness", 0.5f);
			if (!std::isfinite(s.canvasX) || !std::isfinite(s.canvasY) || !std::isfinite(s.brightness)
				|| s.canvasX < 0.0f || s.canvasX > 1.0f || s.canvasY < 0.0f || s.canvasY > 1.0f
				|| s.brightness < 0.0f || s.brightness > 1.0f)
			{
				Log("Constellations: skip " + path + " (star '" + s.id + "' out of range)");
				starsOk = false;
				break;
			}
			const std::string tone = sj.value("tone", std::string("white"));
			bool toneKnown = true;
			s.tint = ConstellationToneColor(tone, toneKnown);
			if (!toneKnown)
			{
				Log("Constellations: unknown tone '" + tone + "' in " + path + " (star '" + s.id + "'); using warm_white");
			}
			s.principal = s.brightness >= kConstellationPrincipalBrightness;
			// Slightly softer than raw JSON so dusk doesn't read as constellation-only.
			s.brightness = std::clamp(s.brightness * 0.92f, 0.0f, 1.0f);
			s.size = 0.11f + 0.09f * s.brightness;
			c.stars.push_back(std::move(s));
		}
		if (!starsOk || c.stars.empty())
		{
			continue;
		}
		if (!c.poleStarId.empty() && starIds.count(c.poleStarId) == 0)
		{
			Log("Constellations: skip " + path + " (pole_star_id '" + c.poleStarId + "' not in stars[])");
			continue;
		}

		formationIds.insert(c.id);
		m_constellations.push_back(std::move(c));
	}

	Log("Constellations: loaded " + std::to_string(m_constellations.size()) + " formation(s) from "
		+ std::string(kConstellationDir));
}

void WeatherSystem::BuildConstellationDirections()
{
	for (ConstellationRuntime& c : m_constellations)
	{
		float ax = 0.5f;
		float ay = 0.5f;
		Vector3 center{};
		const bool polar = !c.poleStarId.empty();
		if (polar)
		{
			center = CelestialPoleAxis();
			for (const ConstellationStarRuntime& s : c.stars)
			{
				if (s.id == c.poleStarId)
				{
					ax = s.canvasX;
					ay = s.canvasY;
					break;
				}
			}
		}
		else
		{
			center = EquatorialDir(c.centerRA, c.centerDec);
		}

		Vector3 east{}, north{};
		CelestialTangentBasis(center, east, north);
		const float rot = DegToRad(c.rotationDeg);
		const float cosR = std::cos(rot);
		const float sinR = std::sin(rot);

		for (ConstellationStarRuntime& s : c.stars)
		{
			if (polar && s.id == c.poleStarId)
			{
				s.restDir = CelestialPoleAxis();
				continue;
			}
			float u = (s.canvasX - ax) * c.aspectRatio;
			if (c.mirrorX)
			{
				u = -u;
			}
			float v = (ay - s.canvasY);
			const float ur = u * cosR - v * sinR;
			const float vr = u * sinR + v * cosR;
			const float oxDeg = ur * c.scaleDeg;
			const float oyDeg = vr * c.scaleDeg;
			s.restDir = ExpMapOnSphere(center, east, north, DegToRad(oxDeg), DegToRad(oyDeg));
			s.size *= 1.5;
		}
	}
}

void WeatherSystem::BuildProceduralStars()
{
	m_proceduralStars.clear();
	m_proceduralStars.reserve(static_cast<size_t>(kStarCount));

	std::vector<Vector3> principals;
	for (const ConstellationRuntime& c : m_constellations)
	{
		if (!c.enabled)
		{
			continue;
		}
		for (const ConstellationStarRuntime& s : c.stars)
		{
			if (s.principal)
			{
				principals.push_back(s.restDir);
			}
		}
	}
	const float rejectCos = std::cos(DegToRad(kProceduralRejectSepDeg));

	auto tooClose = [&](Vector3 dir) -> bool {
		for (const Vector3& p : principals)
		{
			if (Vector3DotProduct(dir, p) > rejectCos)
			{
				return true;
			}
		}
		return false;
	};

	for (int i = 0; i < kStarCount; ++i)
	{
		Vector3 restDir{};
		bool accepted = false;
		int chosen = i;
		for (int attempt = 0; attempt < 48; ++attempt)
		{
			chosen = i * 97 + attempt * 131;
			const float ra = Hash01(chosen, 11) * 360.0f;
			const float u = Hash01(chosen, 29);
			const float dec = RadToDeg(std::asin(std::clamp(2.0f * u - 1.0f, -1.0f, 1.0f)));
			restDir = EquatorialDir(ra, dec);
			if (!tooClose(restDir))
			{
				accepted = true;
				break;
			}
		}
		if (!accepted)
		{
			const float ra = Hash01(i, 11) * 360.0f;
			const float u = Hash01(i, 29);
			const float dec = RadToDeg(std::asin(std::clamp(2.0f * u - 1.0f, -1.0f, 1.0f)));
			restDir = EquatorialDir(ra, dec);
			chosen = i;
		}

		ProceduralStarRuntime star;
		star.restDir = restDir;
		const float typeRoll = Hash01(chosen, 47);
		float mag = 0.55f;
		float size = 0.16f;
		Color tint{ 230, 235, 255, 255 };
		if (typeRoll < 0.22f)
		{
			tint = Color{ 180, 205, 255, 255 };
			mag = 0.70f;
			size = 0.20f;
		}
		else if (typeRoll < 0.55f)
		{
			tint = Color{ 235, 238, 255, 255 };
			mag = 0.58f;
			size = 0.17f;
		}
		else if (typeRoll < 0.82f)
		{
			tint = Color{ 255, 236, 190, 255 };
			mag = 0.48f;
			size = 0.15f;
		}
		else
		{
			tint = Color{ 255, 190, 140, 255 };
			mag = 0.40f;
			size = 0.14f;
		}
		mag *= 0.75f + 0.45f * Hash01(chosen, 61);
		size *= 0.85f + 0.40f * Hash01(chosen, 67);
		// ~15% early-twilight "beacon" stars so constellations are not alone at dusk.
		const float earlyRoll = Hash01(chosen, 83);
		if (earlyRoll > 0.85f)
		{
			mag = std::max(mag, 0.88f + 0.12f * Hash01(chosen, 89));
			size = std::max(size, 0.18f);
		}
		else if (earlyRoll > 0.72f)
		{
			mag = std::max(mag, 0.72f + 0.10f * Hash01(chosen, 89));
		}
		star.mag = mag;
		star.size = size * 1.25;
		star.tint = tint;
		star.omega = 1.2f + 6.5f * Hash01(chosen, 71);
		star.phase = Hash01(chosen, 73) * (2.0f * PI);
		const float steady = Hash01(chosen, 79);
		star.flickerAmt = 0.04f + 0.16f * (1.0f - steady);
		m_proceduralStars.push_back(star);
	}
}

void WeatherSystem::DrawProceduralStars(Camera camera, float siderealDeg, float skyLum, float overcastDim,
	float drawCullEl, float timeSec) const
{
	for (const ProceduralStarRuntime& star : m_proceduralStars)
	{
		const Vector3 dir = RotateCelestial(star.restDir, siderealDeg);
		if (ElevationDegFromDir(dir) < drawCullEl)
		{
			continue;
		}
		const float flicker = 1.0f - star.flickerAmt
			+ star.flickerAmt * (0.5f + 0.5f * std::sin(timeSec * star.omega + star.phase));
		const float vis = BodyContrastVis(star.mag * flicker, skyLum) * overcastDim;
		if (vis < 0.02f)
		{
			continue;
		}
		Color tint = star.tint;
		tint.a = static_cast<unsigned char>(std::clamp(static_cast<int>(255.0f * vis), 0, 255));
		DrawCelestialDisc(camera, SkyWorldPosFromDir(camera, dir), star.size, tint, 6);
	}
}

void WeatherSystem::DrawConstellations(Camera camera, float siderealDeg, float skyLum, float overcastDim,
	float drawCullEl, float timeSec) const
{
	for (const ConstellationRuntime& c : m_constellations)
	{
		if (!c.enabled)
		{
			continue;
		}
		for (const ConstellationStarRuntime& s : c.stars)
		{
			const Vector3 dir = RotateCelestial(s.restDir, siderealDeg);
			if (ElevationDegFromDir(dir) < drawCullEl)
			{
				continue;
			}
			const float flicker = s.principal ? 1.0f
				: (0.96f + 0.04f * std::sin(timeSec * 1.7f + s.brightness * 9.0f));
			const float vis = BodyContrastVis(s.brightness * flicker, skyLum) * overcastDim;
			if (vis < 0.02f)
			{
				continue;
			}
			Color tint = s.tint;
			tint.a = static_cast<unsigned char>(std::clamp(static_cast<int>(255.0f * vis), 0, 255));
			DrawCelestialDisc(camera, SkyWorldPosFromDir(camera, dir), s.size, tint, 6);
		}
	}
}

void WeatherSystem::DrawCelestialBodies(Camera camera, const SkyAtmosphereState& atm)
{
	const float dayAmount = atm.dayAmount;
	const float overcastDim = 1.0f - 0.85f * std::clamp(atm.overcastFade, 0.0f, 1.0f);
	auto clearOrreryAnimIfFinished = [this]() {
		if (m_orreryAnimActive && m_orreryAnimDuration > 0.0f
			&& m_orreryAnimElapsed >= m_orreryAnimDuration)
		{
			m_orreryAnimActive = false;
			m_orreryAnimDuration = 0.0f;
			m_orreryAnimElapsed = 0.0f;
		}
	};
	if (overcastDim < 0.08f)
	{
		// Planets not drawn; still retire finished anim so state does not stick.
		clearOrreryAnimIfFinished();
		return;
	}

	const float sidereal = SiderealYawDeg();
	const float skyLum = SkyLuminance(dayAmount);
	const float timeSec = static_cast<float>(GetTime());
	// Path/amber use world el=0; draw cull at sky-dome skirt (iso terrain join).
	const float drawCullEl = -kSkySkirtDeg;

	const float sunAz = atm.sunAz;
	const float sunEl = atm.sunEl;
	const Vector3 sunDir = atm.sunDir;

	rlDisableDepthTest();
	rlDisableDepthMask();
	rlDisableBackfaceCulling();

	auto drawIfAboveHorizon = [&](Vector3 dirAlreadyRotated, float radius, Color color, int segs) {
		const float el = ElevationDegFromDir(dirAlreadyRotated);
		if (el < drawCullEl)
		{
			return;
		}
		DrawCelestialDisc(camera, SkyWorldPosFromDir(camera, dirAlreadyRotated), radius, color, segs);
	};

	// --- Stars: baked procedural field + authored constellations (10.2 E) ---
	DrawProceduralStars(camera, sidereal, skyLum, overcastDim, drawCullEl, timeSec);
	DrawConstellations(camera, sidereal, skyLum, overcastDim, drawCullEl, timeSec);

	// --- Planets: Phase B poses; Phase F rest-frame slerp when animating ---
	{
		const int state = std::clamp(m_orreryState, 0, 9);
		const bool animating = m_orreryAnimActive && m_orreryAnimDuration > 0.0f;
		float ease = 0.0f;
		bool finishAfterDraw = false;
		if (animating)
		{
			const float u = std::clamp(m_orreryAnimElapsed / m_orreryAnimDuration, 0.0f, 1.0f);
			ease = OrreryAnimEase(u);
			finishAfterDraw = (u >= 1.0f);
		}

		for (int frame = 0; frame < 8; ++frame)
		{
			Vector3 dir;
			if (animating)
			{
				const Vector3 restEnd = PlanetRestDir(state, frame);
				const Vector3 rest = UnitSlerp(m_orreryAnimRestStart[frame], restEnd, ease);
				dir = RotateCelestial(rest, sidereal);
			}
			else
			{
				dir = PlanetSkyDir(state, frame, sidereal);
			}
			const float intrinsic = 0.78f + 0.08f * static_cast<float>(frame % 3);
			const float vis = BodyContrastVis(intrinsic, skyLum) * overcastDim;
			if (vis < 0.02f)
			{
				continue;
			}
			Color col = kPlanetColors[frame];
			col.a = static_cast<unsigned char>(std::clamp(static_cast<int>(255.0f * vis), 0, 255));
			const float planetR = kPlanetRadius + static_cast<float>(frame) * 0.012f;
			// Phase C: faint night aura only (very discrete).
			if (dayAmount < 0.35f && vis > 0.08f)
			{
				Color aura = col;
				aura.a = static_cast<unsigned char>(
					std::clamp(static_cast<int>(40.0f * vis * (1.0f - dayAmount)), 0, 55));
				DrawCelestialGlowRadial(
					camera, SkyWorldPosFromDir(camera, dir), planetR * 2.2f, aura, 12);
			}
			drawIfAboveHorizon(dir, planetR, col, 8);
		}

		// e=1 frame drawn above; clear only after so snap path cannot skip that sample.
		if (finishAfterDraw)
		{
			clearOrreryAnimIfFinished();
		}
	}

	// --- Moons: Modelo A from frame atm cache (same dirs as sky scatter / softShade) ---
	{
		const float moonNight = 1.0f - dayAmount;
		// Weather 10.4 closeout: day lit blue-white at near-opaque alpha (was ~0.62 gray wash).
		// Solid disc stays alpha-blended (not additive). SoftShade = final EvaluateSkyColor.
		const float dayLitFloor = 0.94f;
		const float moonVisGate = std::clamp(
			(moonNight + 0.42f * dayAmount) * overcastDim, 0.0f, 1.0f);
		if (moonVisGate > 0.02f && atm.moonsValid)
		{
			struct MoonDraw
			{
				Vector3 dir;
				float illumination;
				float elevationDeg;
				float radius;
				bool trammel;
			};
			const MoonDraw moons[2] = {
				{ atm.tramDir, atm.tramIllum, atm.tramElevDeg, atm.tramRadius, true },
				{ atm.felDir, atm.felIllum, atm.felElevDeg, atm.felRadius, false },
			};

			for (const MoonDraw& moon : moons)
			{
				if (moon.elevationDeg < drawCullEl)
				{
					continue;
				}
				const Vector3 worldPos = SkyWorldPosFromDir(camera, moon.dir);
				const float litA = std::clamp(
					(moonNight * (0.78f + 0.22f * moon.illumination)
						+ dayAmount * dayLitFloor * (0.92f + 0.08f * moon.illumination))
					* overcastDim,
					0.0f, 1.0f);
				// Day: cooler blue-white; night: warm cream (Trammel) / cool (Felucca).
				Color dayHigh = moon.trammel ? Color{ 228, 242, 255, 255 } : Color{ 214, 236, 255, 255 };
				Color nightHigh = moon.trammel ? Color{ 255, 248, 228, 255 } : Color{ 232, 242, 255, 255 };
				Color amberLit = moon.trammel ? Color{ 255, 185, 125, 255 } : Color{ 225, 195, 170, 255 };
				Color noonLit = LerpColorRGB(nightHigh, dayHigh, dayAmount);
				Color lit = HorizonWarmLit(
					noonLit, amberLit, moon.elevationDeg - kWorldHorizonDeg, kMoonWarmthElDeg);
				lit.a = static_cast<unsigned char>(std::clamp(static_cast<int>(255.0f * litA), 0, 255));

				// Glow behind disc — discreet alpha (not additive); fade by day.
				const float altWarm = 1.0f - Smoothstep(0.0f, 28.0f,
					std::max(0.0f, moon.elevationDeg - kWorldHorizonDeg));
				const float glowStr = moon.illumination * moonVisGate
					* (0.55f + 0.45f * altWarm) * overcastDim
					* (0.22f + 0.78f * moonNight);
				if (glowStr > 0.02f)
				{
					Color glow = HorizonWarmLit(
						moon.trammel ? Color{ 255, 242, 215, 255 } : Color{ 210, 228, 255, 255 },
						amberLit,
						moon.elevationDeg - kWorldHorizonDeg,
						kMoonWarmthElDeg);
					glow.a = static_cast<unsigned char>(
						std::clamp(static_cast<int>(88.0f * glowStr), 0, 110));
					const float glowR = moon.radius * kMoonGlowRadiusScale * (1.0f + 0.15f * altWarm);
					DrawCelestialGlowRadial(camera, worldPos, glowR, glow, 20);
				}

				// Dark limb: final sky in this direction (includes lunar scatter); no self-light.
				Color softShade{ 0, 0, 0, 0 };
				const float darkFrac = 1.0f - moon.illumination;
				const float phaseWantsShade = Smoothstep(0.08f, 0.95f, darkFrac);
				if (phaseWantsShade > 0.01f)
				{
					const Color localSky = EvaluateSkyColor(moon.dir, atm);
					const float dayFade = Smoothstep(0.02f, 0.65f, dayAmount);
					softShade = LerpSkyColor(Color{ 0, 0, 0, 255 }, localSky, dayFade);
					softShade.a = 255;
				}

				const float lightAng = MoonLightAngleOnBillboard(
					camera, worldPos, moon.dir, sunDir);
				DrawCelestialMoonPhase(
					camera, worldPos, moon.radius, lit, moon.illumination, lightAng, softShade, 28);
			}
		}
	}

	// --- Sun: core + additive radial corona (restore alpha blend after) ---
	if (overcastDim > 0.05f)
	{
		if (sunEl > drawCullEl - kSunAngularRadiusDeg)
		{
			const Vector3 sunPos = SkyWorldPosFromDir(camera, sunDir);
			const Color noonDisc{ 255, 248, 210, 255 };
			const Color amberDisc{ 255, 150, 60, 255 };
			const Color noonCorona{ 255, 236, 190, 255 };
			const Color amberCorona{ 255, 150, 70, 255 };
			const float elAboveLip = std::max(0.0f, sunEl - kWorldHorizonDeg);
			Color disc = HorizonWarmLit(noonDisc, amberDisc, elAboveLip, kSunWarmthElDeg);
			Color corona = HorizonWarmLit(noonCorona, amberCorona, elAboveLip, kSunWarmthElDeg);
			disc.a = static_cast<unsigned char>(std::clamp(static_cast<int>(255.0f * overcastDim), 0, 255));
			const float horizonSoft = 1.0f - Smoothstep(0.0f, 18.0f, elAboveLip);
			// Additive: lower alpha avoids overexposure; warm RGB stays bright on blue sky.
			corona.a = static_cast<unsigned char>(
				std::clamp(static_cast<int>((70.0f + 35.0f * horizonSoft) * overcastDim), 0, 120));
			const float coronaR = kSunCoronaRadius * (1.0f + 0.12f * horizonSoft);
			rlDrawRenderBatchActive();
			rlSetBlendMode(RL_BLEND_ADDITIVE);
			DrawCelestialGlowRadial(camera, sunPos, coronaR, corona, 24);
			rlDrawRenderBatchActive();
			rlSetBlendMode(RL_BLEND_ALPHA);
			DrawCelestialDisc(camera, sunPos, kSunDiscRadius, disc, 16);
		}
	}

	// Shooting stars (sky-space; culled like other bodies). A launched one
	// (LaunchShootingStar) is meant to be seen, so it is drawn larger.
	for (int i = 0; i < kShootingStarSlots; ++i)
	{
		const ShootingStar& s = m_shootingStars[i];
		if (!s.active)
		{
			continue;
		}
		const float el = ElevationDegFromDir(s.dir);
		if (el < drawCullEl)
		{
			continue;
		}
		const float u = std::clamp(s.life / std::max(0.05f, s.duration), 0.0f, 1.0f);
		const float fade = (u < 0.2f) ? (u / 0.2f) : (1.0f - (u - 0.2f) / 0.8f);
		const Vector3 tip = SkyWorldPosFromDir(camera, s.dir);
		Vector3 trailDir = Vector3Normalize(Vector3Subtract(s.dir, Vector3Scale(s.vel, 0.08f)));
		const Vector3 tail = SkyWorldPosFromDir(camera, trailDir);
		Color head{ 255, 255, 245, static_cast<unsigned char>(std::clamp(static_cast<int>(230.0f * fade), 0, 255)) };
		Color mid{ 200, 220, 255, static_cast<unsigned char>(std::clamp(static_cast<int>(140.0f * fade), 0, 255)) };
		if (s.bright)
		{
			// A streak to be seen on video: a long tail of overlapping discs,
			// thinning and fading back from a bright head.
			const Vector3 longTail = Vector3Normalize(Vector3Subtract(s.dir, Vector3Scale(s.vel, 0.30f)));
			constexpr int kSteps = 28;
			rlDrawRenderBatchActive();
			rlSetBlendMode(RL_BLEND_ADDITIVE);
			for (int k = kSteps; k >= 0; --k)
			{
				const float t = static_cast<float>(k) / kSteps;   // 0 head, 1 tail end
				const Vector3 d = Vector3Normalize(Vector3Lerp(s.dir, longTail, t));
				const float a = fade * (1.0f - t) * (1.0f - t);
				Color c{ static_cast<unsigned char>(255 - 70 * t), static_cast<unsigned char>(255 - 40 * t), 255,
					static_cast<unsigned char>(std::clamp(static_cast<int>(255.0f * a), 0, 255)) };
				DrawCelestialDisc(camera, SkyWorldPosFromDir(camera, d), 0.9f * (1.0f - 0.75f * t), c, 8);
			}
			rlDrawRenderBatchActive();
			rlSetBlendMode(RL_BLEND_ALPHA);
			continue;
		}
		const float size = 1.0f;
		DrawCelestialDisc(camera, tip, 0.35f * size, head, 6);
		DrawCelestialDisc(camera, Vector3Lerp(tip, tail, 0.45f), 0.22f * size, mid, 5);
		DrawCelestialDisc(camera, tail, 0.12f * size,
			Color{ 160, 190, 255, static_cast<unsigned char>(std::clamp(static_cast<int>(80.0f * fade), 0, 255)) }, 4);
	}

	// Sandbox: ±12h trails; each sample uses its own seasonal day-circle (not live-sky circle).
	if (m_drawCelestialPathTrail)
	{
		const unsigned int baseMonth = std::clamp(g_month, 1u, 12u);
		const unsigned int baseDay = std::clamp(g_dayOfMonth, 1u, 28u);
		const float nowHours = GetSmoothClockHours();
		auto markSunOffset = [&](float offsetHours) {
			unsigned int month = baseMonth;
			unsigned int day = baseDay;
			float hour = nowHours + offsetHours;
			NormalizeSampleCivilTime(month, day, hour);
			const float tDays = CivilDayFraction(month, day, hour);
			const SunDayCircle sc = BuildSunDayCircle(
				SeasonalSunPeakElDegAt(static_cast<double>(tDays)));
			float az = 0.0f;
			float el = 0.0f;
			SunAzElFromClock(hour, sc, az, el);
			if (el < drawCullEl)
			{
				return;
			}
			const Vector3 dir = SkyDirFromAzEl(az, el);
			Color mark{ 255, 220, 120, 180 };
			if (std::fabs(hour - kSunCulminationHour) < 0.05f)
			{
				mark = Color{ 255, 255, 255, 255 };
			}
			else if (std::fabs(hour - SeasonalSunriseHour()) < 0.05f
				|| std::fabs(hour - SeasonalSunsetHour()) < 0.05f)
			{
				mark = Color{ 255, 160, 80, 220 };
			}
			DrawCelestialDisc(camera, SkyWorldPosFromDir(camera, dir), 0.55f, mark, 8);
		};
		for (int slot = -24; slot <= 24; ++slot)
		{
			markSunOffset(static_cast<float>(slot) * 0.5f);
		}
	}
	if (m_drawMoonPathTrail)
	{
		// ±12h sliding window; EvaluateMoonsAtCivil builds peak/circle for that sample date.
		const unsigned int baseMonth = std::clamp(g_month, 1u, 12u);
		const unsigned int baseDay = std::clamp(g_dayOfMonth, 1u, 28u);
		const float nowHours = GetSmoothClockHours();
		auto markMoonOffset = [&](float offsetHours, bool fine) {
			MoonState tram{};
			MoonState fel{};
			EvaluateMoonsAtCivil(baseMonth, baseDay, nowHours + offsetHours, tram, fel);
			auto drawMark = [&](const MoonState& m, Color c) {
				const bool below = m.elevationDeg < drawCullEl;
				if (below)
				{
					c.a = static_cast<unsigned char>(std::clamp(static_cast<int>(c.a) / 3, 40, 90));
				}
				DrawCelestialDisc(camera, SkyWorldPosFromDir(camera, m.dir),
					fine ? (below ? 0.20f : 0.28f) : (below ? 0.30f : 0.42f), c, 6);
			};
			drawMark(tram, fine ? Color{ 255, 200, 160, 160 } : Color{ 255, 180, 120, 200 });
			drawMark(fel, fine ? Color{ 160, 200, 255, 160 } : Color{ 140, 190, 255, 200 });
		};
		for (int slot = -24; slot <= 24; ++slot)
		{
			markMoonOffset(static_cast<float>(slot) * 0.5f, false);
		}
		constexpr float kFineStepH = 5.0f / 60.0f;
		for (float o = -0.5f; o <= 0.5f + 1.0e-4f; o += kFineStepH)
		{
			markMoonOffset(o, true);
		}
		for (float o = -12.0f; o <= -11.5f + 1.0e-4f; o += kFineStepH)
		{
			markMoonOffset(o, true);
		}
		for (float o = 11.5f; o <= 12.0f + 1.0e-4f; o += kFineStepH)
		{
			markMoonOffset(o, true);
		}
	}

	rlColor4ub(255, 255, 255, 255);
	rlDrawRenderBatchActive();
	rlEnableDepthMask();
	rlEnableDepthTest();
}

void WeatherSystem::DrawSkyCloudQuads() const
{
	if (CountActiveSkyClouds() == 0)
	{
		return;
	}

	const auto& clouds = g_spriteTable[kCloudSpriteShape];
	if (clouds.empty())
	{
		return;
	}

	// Same continuous dayAmount as sky gradient (dusk + dawn). Soft night floor so
	// fluff stays readable; Clear stays bright, storm band darker gray.
	const float dayAmount = SkyDayAmount();
	const float shade = 0.75f + 0.25f * dayAmount;
	const bool stormTint = SkyFluffUsesStormTint(m_type);
	const float baseR = stormTint ? 130.0f : 245.0f;
	const float baseG = stormTint ? 135.0f : 245.0f;
	const float baseB = stormTint ? 145.0f : 250.0f;
	const unsigned char tr = static_cast<unsigned char>(std::clamp(static_cast<int>(baseR * shade), 0, 255));
	const unsigned char tg = static_cast<unsigned char>(std::clamp(static_cast<int>(baseG * shade), 0, 255));
	const unsigned char tb = static_cast<unsigned char>(std::clamp(static_cast<int>(baseB * shade), 0, 255));

	rlDisableDepthMask();
	BeginShaderMode(g_alphaDiscard);
	BeginBlendMode(BLEND_ALPHA);

	for (const SkyCloud& c : m_skyClouds)
	{
		if (!c.active)
		{
			continue;
		}
		const int idx = c.frame % static_cast<int>(clouds.size());
		const SpriteFrame& cloud = clouds[idx];
		if (cloud.texture.id == 0)
		{
			continue;
		}

		const float age = std::max(0.0f, c.maxLife - c.life);
		const float fadeIn = std::min(1.0f, age / kSkyCloudFadeInSec);
		const float fadeOut = std::min(1.0f, c.life * 0.25f);
		const unsigned char a = static_cast<unsigned char>(
			std::clamp(static_cast<int>(255.0f * c.alpha * fadeIn * fadeOut), 0, 220));
		const Color tint = { tr, tg, tb, a };
		const float aspect = (cloud.height > 0)
			? (static_cast<float>(cloud.width) / static_cast<float>(cloud.height))
			: 1.5f;
		const float halfX = c.size * 0.5f;
		const float halfZ = (c.size / std::max(0.35f, aspect)) * 0.5f;
		DrawTexturedXZQuad(
			cloud.texture,
			Vector3{ c.worldX, c.worldY, c.worldZ },
			halfX,
			halfZ,
			tint);
	}

	EndBlendMode();
	EndShaderMode();
	rlEnableDepthMask();
}

void WeatherSystem::DrawSkyLayer(Camera camera, bool useHemisphereDome)
{
	m_lastCamera = camera;
	m_hasCamera = true;

	// Gradient + high cloud billboards are for first-person look-up only.
	if (!g_firstPersonEnabled || !WantsOpenSky())
	{
		return;
	}

	// One atmosphere sample for this frame — dome verts and moon silhouettes share it.
	const SkyAtmosphereState atm = BuildSkyAtmosphereState();
	if (useHemisphereDome)
	{
		DrawSkyHemisphere(camera, atm);
	}
	else
	{
		DrawSkyGradient(camera); // title/menu: non-directional panel
	}
	DrawCelestialBodies(camera, atm);
	if (WantsSkyFluff() || CountActiveSkyClouds() > 0)
	{
		DrawSkyCloudQuads();
	}
}

void WeatherSystem::DrawEdgeClouds(Camera camera)
{
	if (IsAvatarSheltered() || CountActiveEdgeClouds() == 0)
	{
		return;
	}

	// Day: dayAmount. Night: moonLightAmount (new moons / overcast → off).
	const float dayAmount = SkyDayAmount();
	const float lightGate = (dayAmount > 0.05f) ? dayAmount : GetMoonLightAmount();
	if (lightGate < 0.05f)
	{
		return;
	}

	const auto& clouds = g_spriteTable[kCloudSpriteShape];
	if (clouds.empty())
	{
		return;
	}

	extern float g_DrawScale;

	for (const EdgeCloud& c : m_edgeClouds)
	{
		if (!c.active)
		{
			continue;
		}
		const int idx = c.frame % static_cast<int>(clouds.size());
		const SpriteFrame& cloud = clouds[idx];
		if (cloud.texture.id == 0)
		{
			continue;
		}

		Vector3 worldPos = { c.worldX, c.worldY, c.worldZ };
		Vector2 screenPos = GetWorldToScreen(worldPos, camera);
		Vector2 screenPosRight = GetWorldToScreen(
			Vector3{ c.worldX + 1.0f, c.worldY, c.worldZ }, camera);
		float pixelsPerUnit = Vector2Distance(screenPos, screenPosRight);
		if (pixelsPerUnit < 1.0f)
		{
			pixelsPerUnit = 1.0f;
		}
		if (g_DrawScale > 0.0f)
		{
			screenPos.x /= g_DrawScale;
			screenPos.y /= g_DrawScale;
			pixelsPerUnit /= g_DrawScale;
		}

		// Slightly larger than precip scale so the shadow covers a readable patch of ground.
		const float scale = (pixelsPerUnit / 8.0f) * 1.6f;
		const float xleft = static_cast<float>(cloud.width - cloud.xOffset - 1);
		const float yabove = static_cast<float>(cloud.height - cloud.yOffset - 1);
		const float drawW = static_cast<float>(cloud.width) * scale;
		const float drawH = static_cast<float>(cloud.height) * scale;
		const float drawX = screenPos.x - xleft * scale;
		const float drawY = screenPos.y - yabove * scale;

		// Texture already carries xform-253 alpha; life + lightGate fade the blot.
		const float lifeFade = std::min(1.0f, c.life * 0.35f);
		const float litFade = lifeFade * lightGate;
		const int alphaFloor = (lightGate >= 0.99f) ? 40 : 0;
		const unsigned char tintA = static_cast<unsigned char>(
			std::clamp(static_cast<int>(255.0f * litFade), alphaFloor, 255));
		if (tintA < 1)
		{
			continue;
		}
		Rectangle source = { 0, 0, static_cast<float>(cloud.width), static_cast<float>(cloud.height) };
		Rectangle dest = { drawX, drawY, drawW, drawH };
		BeginBlendMode(BLEND_ALPHA);
		DrawTexturePro(cloud.texture, source, dest, { 0, 0 }, 0.0f, Color{ 255, 255, 255, tintA });
		EndBlendMode();
	}
}

void WeatherSystem::DrawPrecipitationInWorld(Vector3 center, float radius, float height) const
{
	const bool rain = m_type == WeatherType::Rain;
	const bool snow = m_type == WeatherType::Snow;
	if (!EffectsEnabled() || (!rain && !snow) || IsAvatarSheltered())
		return;

	// A box of drops that repeats through the world, so walking and turning move
	// through the rain instead of carrying it along.
	const float box = radius > 0.0f ? radius * 2.0f : 24.0f;
	const int count = (m_intensity == WeatherIntensity::Heavy ? 900
		: m_intensity == WeatherIntensity::Light ? 250 : 500) * (radius > 0.0f ? 2 : 1);
	const float speed = rain ? 28.0f : 3.0f;
	const float time = static_cast<float>(std::fmod(GetTime(), 3600.0));
	auto wrap = [](float value, float middle, float size)
	{
		const float offset = value - middle + size * 0.5f;
		return middle - size * 0.5f + (offset - std::floor(offset / size) * size);
	};
	for (int i = 0; i < count; ++i)
	{
		// Fixed, evenly spread places from three irrational steps.
		const float x = std::fmod(i * 0.8191725f, 1.0f) * box;
		const float y = std::fmod(i * 0.6710436f, 1.0f) * height;
		const float z = std::fmod(i * 0.5497005f, 1.0f) * box;
		const float sway = snow ? sinf(time * 0.8f + i) * 0.4f : 0.0f;
		const Vector3 drop = {
			wrap(x + sway, center.x, box),
			wrap(y - time * speed, center.y, height),
			wrap(z, center.z, box) };
		if (radius > 0.0f && Vector2Distance({ drop.x, drop.z }, { center.x, center.z }) > radius)
			continue;
		if (rain)
			DrawLine3D(drop, Vector3{ drop.x, drop.y + 0.7f, drop.z }, Color{ 170, 185, 215, 150 });
		else
			DrawCube(drop, 0.05f, 0.05f, 0.05f, Color{ 240, 244, 255, 230 });
	}
}

Color WeatherSystem::GetVeilColor() const
{
	if (!EffectsEnabled() || IsAvatarSheltered())
		return BLANK;
	if (m_fogFade > 0.01f)
	{
		const int a = static_cast<int>(kFogVeilAlpha * m_fogFade * m_fogIntensityScale);
		return Color{ 220, 225, 230, static_cast<unsigned char>(std::clamp(a, 0, 255)) };
	}
	if (m_overcastFade > 0.01f && g_isDay)
	{
		const int a = static_cast<int>(kOvercastVeilAlpha * m_overcastFade * OvercastVeilScale(m_intensity));
		return Color{ 40, 45, 55, static_cast<unsigned char>(std::clamp(a, 0, 255)) };
	}
	return BLANK;
}

void WeatherSystem::Draw(Camera camera)
{
	m_lastCamera = camera;
	m_hasCamera = true;

	if (!EffectsEnabled())
	{
		return;
	}

	const bool drawPrecip = ShouldDrawPrecipitation()
		|| (m_type == WeatherType::Rain || m_type == WeatherType::Snow)
		|| (IsFadingOut() && CountActiveParticles() > 0 && m_fallSpeed > 0.0f);
	const bool drawSparkle = (m_type == WeatherType::Sparkle);

	const bool sheltered = IsAvatarSheltered();

	// Ground cloud shadows first; precip/sparkle overlays draw on top so drops
	// are not buried under the blot.
	DrawEdgeClouds(camera);

	if ((drawPrecip || drawSparkle) && !sheltered)
	{
		const auto& frames = g_spriteTable[kPrecipSpriteShape];
		// Sparkle frames vary in size — lock dest to first-frame box so they don't "shrink".
		float sparkleDrawW = 0.0f;
		float sparkleDrawH = 0.0f;
		if (drawSparkle && m_firstFrame >= 0 && m_firstFrame < static_cast<int>(frames.size()))
		{
			sparkleDrawW = static_cast<float>(frames[m_firstFrame].width) * kParticleDrawScale;
			sparkleDrawH = static_cast<float>(frames[m_firstFrame].height) * kParticleDrawScale;
		}

		for (const Particle& p : m_particles)
		{
			if (!p.active)
			{
				continue;
			}

			int frameIndex = 0;
			if (p.splash > 0 && m_useSplashes)
			{
				const int splashLeft = std::max(1, static_cast<int>(p.splash));
				frameIndex = m_firstSplashFrame + (m_splashFrames - splashLeft);
			}
			else if (drawSparkle)
			{
				frameIndex = p.frame;
			}
			else if (m_frameCount > 0)
			{
				frameIndex = m_firstFrame + (p.frame % m_frameCount);
			}
			else
			{
				continue;
			}

			if (frameIndex < 0 || frameIndex >= static_cast<int>(frames.size()))
			{
				continue;
			}

			const SpriteFrame& frame = frames[frameIndex];
			if (frame.texture.id == 0)
			{
				continue;
			}

			float w = static_cast<float>(frame.width) * kParticleDrawScale;
			float h = static_cast<float>(frame.height) * kParticleDrawScale;
			if (drawSparkle && sparkleDrawW > 0.0f && sparkleDrawH > 0.0f)
			{
				w = sparkleDrawW;
				h = sparkleDrawH;
			}
			Rectangle source = { 0, 0, static_cast<float>(frame.width), static_cast<float>(frame.height) };
			Rectangle dest = { p.x, p.y, w, h };

			Color tint = WHITE;
			if (drawSparkle && frame.livePaletteIndex >= 0)
			{
				tint = g_runtimePalette[frame.livePaletteIndex & 255];
				tint.a = 255;
			}

			DrawTexturePro(frame.texture, source, dest, { 0, 0 }, 0.0f, tint);
		}
	}

	if (!sheltered && m_overcastFade > 0.01f && g_isDay)
	{
		const unsigned char a = static_cast<unsigned char>(
			std::clamp(static_cast<int>(kOvercastVeilAlpha * m_overcastFade * OvercastVeilScale(m_intensity)), 0, 255));
		DrawRectangle(0, 0, int(g_Engine->m_RenderWidth), int(g_Engine->m_RenderHeight), Color{ 40, 45, 55, a });
	}

	if (!sheltered && m_fogFade > 0.01f)
	{
		// Slightly stronger veil at night so Fog still reads on a dark scene.
		const float nightBoost = g_isDay ? 1.0f : 1.15f;
		const unsigned char a = static_cast<unsigned char>(
			std::clamp(static_cast<int>(kFogVeilAlpha * m_fogFade * nightBoost * m_fogIntensityScale), 0, 255));
		DrawRectangle(0, 0, int(g_Engine->m_RenderWidth), int(g_Engine->m_RenderHeight), Color{ 220, 225, 230, a });
	}
}

void WeatherSystem::SyncWeatherMusic()
{
	if (!g_SoundSystem || !EffectsEnabled())
	{
		return;
	}

	StopWeatherMusicIfPlaying();

	int track = -1;
	if (m_type == WeatherType::Rain)
	{
		track = m_music.musicRainTrack;
	}
	else if (m_type == WeatherType::Snow)
	{
		track = m_music.musicSnowTrack;
	}

	if (track < 0)
	{
		return;
	}

	m_activeWeatherMusicPath = BuildU7MusicPath(track);
	g_SoundSystem->PlayMusic(m_activeWeatherMusicPath);
}

void WeatherSystem::StopWeatherMusicIfPlaying()
{
	if (!g_SoundSystem || m_activeWeatherMusicPath.empty())
	{
		m_activeWeatherMusicPath.clear();
		return;
	}

	g_SoundSystem->StopMusic(m_activeWeatherMusicPath);
	m_activeWeatherMusicPath.clear();
}

nlohmann::json WeatherSystem::SaveToJson() const
{
	nlohmann::json j;
	j["type"] = static_cast<int>(m_type);
	j["phase"] = static_cast<int>(m_phase);
	j["intensity"] = static_cast<int>(m_intensity);
	j["remainingMinutes"] = m_remainingMinutes;
	j["hasEggOrigin"] = m_hasEggOrigin;
	j["eggObjectId"] = m_eggObjectId;
	j["eggOrigin"] = { m_eggOrigin.x, m_eggOrigin.y, m_eggOrigin.z };
	j["manualOverride"] = m_manualOverride;
	j["manualOrigin"] = { m_manualOrigin.x, m_manualOrigin.y, m_manualOrigin.z };
	j["musicRainTrack"] = m_music.musicRainTrack;
	j["musicSnowTrack"] = m_music.musicSnowTrack;
	j["targetCount"] = m_targetCount;
	j["bursts"] = m_bursts;
	j["delay"] = m_delay;
	j["direction"] = m_direction;
	j["windDir"] = m_windDir;
	j["windYawDeg"] = m_windYawDeg;
	j["windSpeed"] = static_cast<int>(m_windSpeed);
	j["windSpeedHasOff"] = true;
	j["fogFade"] = m_fogFade;
	j["overcastFade"] = m_overcastFade;
	j["orreryState"] = m_orreryState;
	return j;
}

void WeatherSystem::LoadFromJson(const nlohmann::json& j)
{
	Init();
	if (j.is_null() || !j.is_object())
	{
		return;
	}

	const int type = j.value("type", 0);
	if (type >= 0 && type <= 6)
	{
		m_type = static_cast<WeatherType>(type);
	}
	const int phase = j.value("phase", 0);
	if (phase >= 0 && phase <= 5)
	{
		m_phase = static_cast<WeatherPhase>(phase);
	}
	const int intensity = j.value("intensity", 1);
	if (intensity >= 0 && intensity <= 2)
	{
		m_intensity = static_cast<WeatherIntensity>(intensity);
	}
	m_remainingMinutes = j.value("remainingMinutes", 0);
	m_hasEggOrigin = j.value("hasEggOrigin", false);
	m_eggObjectId = j.value("eggObjectId", -1);
	if (j.contains("eggOrigin") && j["eggOrigin"].is_array() && j["eggOrigin"].size() >= 3)
	{
		m_eggOrigin.x = j["eggOrigin"][0].get<float>();
		m_eggOrigin.y = j["eggOrigin"][1].get<float>();
		m_eggOrigin.z = j["eggOrigin"][2].get<float>();
	}
	m_manualOverride = j.value("manualOverride", false);
	if (j.contains("manualOrigin") && j["manualOrigin"].is_array() && j["manualOrigin"].size() >= 3)
	{
		m_manualOrigin.x = j["manualOrigin"][0].get<float>();
		m_manualOrigin.y = j["manualOrigin"][1].get<float>();
		m_manualOrigin.z = j["manualOrigin"][2].get<float>();
	}
	m_music.musicRainTrack = j.value("musicRainTrack", 4);
	m_music.musicSnowTrack = j.value("musicSnowTrack", 5);
	m_targetCount = j.value("targetCount", 0);
	m_bursts = j.value("bursts", 0);
	m_delay = j.value("delay", 0);
	m_direction = j.value("direction", 0);
	m_windDir = j.value("windDir", m_direction);
	m_windDir = ((m_windDir % 8) + 8) % 8;
	m_direction = m_windDir;
	m_windYawDeg = j.value("windYawDeg", static_cast<float>(m_windDir) * 45.0f);
	while (m_windYawDeg < 0.0f)
	{
		m_windYawDeg += 360.0f;
	}
	while (m_windYawDeg >= 360.0f)
	{
		m_windYawDeg -= 360.0f;
	}
	// New: 0=Off … 3=Heavy. Legacy saves used 0–2 as L/M/H (no Off) → +1.
	if (j.contains("windSpeed"))
	{
		int windSpeed = j["windSpeed"].get<int>();
		if (j.value("windSpeedHasOff", false))
		{
			if (windSpeed >= 0 && windSpeed <= 3)
			{
				m_windSpeed = static_cast<WeatherWindSpeed>(windSpeed);
			}
		}
		else if (windSpeed >= 0 && windSpeed <= 2)
		{
			m_windSpeed = static_cast<WeatherWindSpeed>(windSpeed + 1);
		}
	}
	m_fogFade = j.value("fogFade", 0.0f);
	m_overcastFade = j.value("overcastFade", 0.0f);
	// Always recompute from plot flags (B0 polarity). Ignores saved orreryState so pre-patch
	// saves (inverted unset-count) and debug snaps do not stick after load; flags are source of truth.
	RefreshOrreryStateFromFlags();
	if (m_fogFade > 0.01f)
	{
		m_fogWasActive = true;
	}

	if (m_type == WeatherType::Clear)
	{
		m_phase = WeatherPhase::Idle;
		m_hasEggOrigin = false;
	}
	else
	{
		ConfigureEffectParams(m_type, m_intensity);
		if (m_targetCount <= 0 && m_maxCount > 0 && !IsFadingOut())
		{
			m_targetCount = (m_phase == WeatherPhase::Steady) ? m_maxCount : 1;
		}
		SyncWeatherMusic();
	}
}

void WeatherSystem::LaunchShootingStar(Vector3 dir, Vector3 heading, float degreesPerSecond, float seconds)
{
	if (Vector3LengthSqr(dir) < 1.0e-6f)
		return;
	dir = Vector3Normalize(dir);
	// Keep the motion in the sky's tangent plane at the start point.
	Vector3 vel = Vector3Subtract(heading, Vector3Scale(dir, Vector3DotProduct(heading, dir)));
	if (Vector3LengthSqr(vel) < 1.0e-6f)
		return;
	// Take the slot that is free, or the one nearest its end.
	int slot = 0;
	for (int i = 0; i < kShootingStarSlots; ++i)
	{
		if (!m_shootingStars[i].active)
		{
			slot = i;
			break;
		}
		if (m_shootingStars[i].life / m_shootingStars[i].duration > m_shootingStars[slot].life / m_shootingStars[slot].duration)
			slot = i;
	}
	ShootingStar& s = m_shootingStars[slot];
	s.active = true;
	s.dir = dir;
	s.vel = Vector3Scale(Vector3Normalize(vel), DegToRad(degreesPerSecond));
	s.life = 0.0f;
	s.duration = std::max(0.1f, seconds);
	s.bright = true;
}
