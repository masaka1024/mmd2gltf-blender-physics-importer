// 接触点の測り直し (Refresh) の符号と、床に置いた箱の高さの回帰テスト。GLB は要らない。
//   法線は A→B、Distance は「すき間 = 正 / 重なり = 負」。姿勢を動かさずに Refresh を呼んだら、
//   ナローフェーズが出した Distance と同じ値に戻るはず。以前は btPersistentManifold の式を
//   法線 B→A の約束のまま写していて、符号が逆になっていた (mmd2gltf-cs-physics Issue #4)。
// 移植元: mmd2gltf-cs-physics tools/compilecheck/Harness.cs
//   (ManifoldRefreshSignRegression / BoxRestHeightRegression)
#include "MmdCollision.h"
#include "MmdPhysicsWorld.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>

using namespace MmdPhysics;

static int Failures = 0;

static TSharedPtr<RigidBody> MakeBody(const TSharedPtr<CollisionShape>& Shape, EPhysicsMode Mode, float Mass, const Vec3& Pos)
{
	TSharedPtr<RigidBody> b = MakeShared<RigidBody>(Shape);
	b->Mode = Mode;
	b->Group = 0;
	b->CollisionMask = 0xFFFF;
	b->WorldTransform = RigidTransform(Quat::Identity, Pos);
	b->SetMassProps(Mass);
	return b;
}

// どの形状も x 方向の半径が 1 なので、中心を 2+gap 離すと表面の距離が gap になる。
// offset: 箱×箱は面がぴったり揃うと GJK が 0 点を返す (符号とは別の話) ので、横へずらす。
static void RefreshSign(const char* Name, const TSharedPtr<CollisionShape>& sa, const TSharedPtr<CollisionShape>& sb,
                        float gap, float offset = 0.0f)
{
	TSharedPtr<RigidBody> a = MakeBody(sa, EPhysicsMode::Dynamic, 1.0f, Vec3(0.0f, 0.0f, 0.0f));
	TSharedPtr<RigidBody> b = MakeBody(sb, EPhysicsMode::Dynamic, 1.0f, Vec3(2.0f + gap, offset, offset * 0.7f));
	TArray<ContactPoint> found;
	GjkEpa::Detect(a.Get(), b.Get(), found);
	PersistentManifold m(a.Get(), b.Get());
	for (const ContactPoint& cp : found) m.AddPoint(cp);
	const int32 before = m.Points.Num();
	m.Refresh();
	bool ok = before > 0 && m.Points.Num() == before;
	for (const ContactPoint& cp : m.Points)
		if (std::fabs(cp.Distance - gap) >= 1e-4f) ok = false;
	if (!ok)
	{
		std::fprintf(stderr, "FAIL Refresh sign (%s, %s, gap %+.4f): points %d -> %d, got [",
		             Name, PersistentManifold::BulletManifoldPoints ? "bullet" : "legacy", gap, before, m.Points.Num());
		for (const ContactPoint& cp : m.Points) std::fprintf(stderr, " %.4f", cp.Distance);
		std::fprintf(stderr, " ]\n");
		Failures++;
	}
}

static void ManifoldRefreshSign()
{
	const bool saved = PersistentManifold::BulletManifoldPoints;
	const bool modes[2] = { true, false };
	const float gaps[2] = { 0.004f, -0.004f };
	for (bool bullet : modes)
	{
		PersistentManifold::BulletManifoldPoints = bullet;
		for (float gap : gaps)
		{
			TSharedPtr<CollisionShape> sph = MakeShared<SphereShape>(1.0f);
			TSharedPtr<CollisionShape> box = MakeShared<BoxShape>(Vec3(1.0f, 1.0f, 1.0f));
			TSharedPtr<CollisionShape> cap = MakeShared<CapsuleShape>(1.0f, 1.0f);   // 軸は Y。x 方向の表面までは 1
			RefreshSign("sphere x sphere", sph, sph, gap);
			RefreshSign("sphere x box", sph, box, gap);
			RefreshSign("box x sphere", box, sph, gap);
			RefreshSign("sphere x capsule", sph, cap, gap);
			RefreshSign("capsule x sphere", cap, sph, gap);
			RefreshSign("capsule x capsule", cap, cap, gap);
			RefreshSign("capsule x box", cap, box, gap);
			RefreshSign("box x capsule", box, cap, gap);
			if (gap < 0.0f) RefreshSign("box x box", box, box, gap, 0.3f);   // GJK+EPA は重なりだけ返す
		}
	}
	PersistentManifold::BulletManifoldPoints = saved;
}

// 床の箱は、中心がちょうど半分の高さで止まるはず。20 秒動かし、最後の 5 秒のずれの最大を見る。
// Refresh の符号が逆だったり SymmetricBreakingDistance が ON だったりすると、箱を支える角の点が
// 捨てられて沈む (箱×箱は 1 ステップに 1 点しか見つからない)。
static void BoxRestHeight(const char* Name, const Vec3& Half, int Hz, int SubSteps, float Tilt, std::initializer_list<float> StartY)
{
	const float dt = 1.0f / (float)Hz;
	PhysicsWorld w;
	w.Gravity = Vec3(0.0f, -98.0f, 0.0f);
	w.FixedTimeStep = dt;
	w.SubSteps = SubSteps;
	TSharedPtr<RigidBody> floor = MakeBody(MakeShared<BoxShape>(Vec3(20.0f, 1.0f, 20.0f)), EPhysicsMode::BoneFollow, 0.0f, Vec3(0.0f, -1.0f, 0.0f));
	floor->Friction = 0.5f;
	w.AddBody(floor);
	TArray<TSharedPtr<RigidBody>> boxes;
	for (float y : StartY)
	{
		TSharedPtr<RigidBody> b = MakeBody(MakeShared<BoxShape>(Half), EPhysicsMode::Dynamic, 1.0f, Vec3(0.0f, y, 0.0f));
		b->Friction = 0.5f;
		if (Tilt != 0.0f)
			b->WorldTransform = RigidTransform(Quat(0.0f, 0.0f, std::sin(Tilt / 2.0f), std::cos(Tilt / 2.0f)), b->WorldTransform.Origin);
		w.AddBody(b);
		boxes.Add(b);
	}
	const int steps = 20 * Hz;
	float worst = 0.0f;
	for (int i = 0; i < steps; i++)
	{
		w.StepSimulation(dt);
		if (i < steps * 3 / 4) continue;
		for (int32 k = 0; k < boxes.Num(); k++)
		{
			const float e = std::fabs(boxes[k]->WorldTransform.Origin.y - Half.y * (float)(2 * k + 1));
			worst = std::isnan(e) ? INFINITY : std::fmax(worst, e);
		}
	}
	const bool ok = worst < 0.002f;
	std::fprintf(ok ? stdout : stderr, "%s box rest height (%s, 1/%d s x %d substeps): worst error %.4f (< 0.002)\n",
	             ok ? "PASS" : "FAIL", Name, Hz, SubSteps, worst);
	if (!ok) Failures++;
}

static void BoxRestHeights()
{
	const Vec3 flat(1.0f, 0.3f, 1.0f), cube(0.5f, 0.5f, 0.5f);
	BoxRestHeight("flat", flat, 30, 4, 0.0f, { 1.0f });
	BoxRestHeight("flat", flat, 30, 2, 0.0f, { 1.0f });
	BoxRestHeight("flat", flat, 60, 1, 0.0f, { 1.0f });
	BoxRestHeight("cube", cube, 30, 4, 0.0f, { 2.0f });
	BoxRestHeight("tilted", flat, 30, 4, 0.35f, { 1.6f });
	BoxRestHeight("stack of 2", flat, 30, 4, 0.0f, { 0.5f, 1.4f });
	BoxRestHeight("cube", cube, 60, 2, 0.0f, { 2.0f });   // 再生・ベイクの刻み
}

int main()
{
	ManifoldRefreshSign();
	BoxRestHeights();
	if (Failures == 0) std::printf("OK\n");
	return Failures == 0 ? 0 : 1;
}
