#include "GroundNavigation.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <queue>
#include <utility>

namespace navigation {
namespace {
using VertexKey = std::array<float, 3>;
using EdgeKey = std::pair<VertexKey, VertexKey>;
VertexKey Key(glm::vec3 p) { return {p.x, p.y, p.z}; }
bool Finite(glm::vec3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
struct EdgeOwner { int face, edge; bool reversed; };
struct Edge { EdgeOwner first{}, second{}; unsigned count = 0; };
struct OpenFace {
  int face;
  double score;
  bool operator>(const OpenFace& other) const {
    return score == other.score ? face > other.face : score > other.score;
  }
};
} // namespace

bool GroundNavigation::Rebuild(std::span<const Face> faces, float maxSlopeDegrees) {
  Clear();
  if (faces.size() > MaxFaces || !std::isfinite(maxSlopeDegrees) || maxSlopeDegrees < 0 || maxSlopeDegrees >= 90)
    return false;
  const double minUp = std::cos(double(maxSlopeDegrees) * std::numbers::pi / 180.0);
  std::map<EdgeKey, Edge> edges;
  mFaces.reserve(faces.size());
  for (const auto& points : faces) {
    if (!std::ranges::all_of(points, Finite)) continue;
    const glm::dvec3 a(points[0]), b(points[1]), c(points[2]);
    const auto normal = glm::cross(b - a, c - a);
    // Reject degenerate, vertical and downward-facing triangles before projection.
    if (normal.y <= 1e-10 || normal.y < minUp * glm::length(normal)) continue;
    const int face = static_cast<int>(mFaces.size());
    mFaces.push_back({points, (a + b + c) / 3.0});
    for (int i = 0; i < 3; ++i) {
      auto p = Key(points[i]);
      auto q = Key(points[(i + 1) % 3]);
      const bool reversed = q < p;
      if (reversed) std::swap(p, q);
      auto& entry = edges[{p, q}];
      if (++entry.count == 1) entry.first = {face, i, reversed};
      else if (entry.count == 2) entry.second = {face, i, reversed};
    }
  }
  for (const auto& [unused, edge] : edges) {
    if (edge.count != 2 || edge.first.reversed == edge.second.reversed) continue;
    mFaces[edge.first.face].neighbors[edge.first.edge] = edge.second.face;
    mFaces[edge.second.face].neighbors[edge.second.edge] = edge.first.face;
    const int portal = static_cast<int>(mPortals.size());
    const auto& points = mFaces[edge.first.face].points;
    const auto mid = (glm::dvec3(points[edge.first.edge]) + glm::dvec3(points[(edge.first.edge + 1) % 3])) * 0.5;
    mPortals.push_back({glm::vec3(mid), {edge.first.face, edge.second.face}});
    mFaces[edge.first.face].portals[edge.first.edge] = portal;
    mFaces[edge.second.face].portals[edge.second.edge] = portal;
  }
  return true;
}

GroundNavigation::Projection GroundNavigation::Project(glm::vec3 position, float maxVerticalDistance) const {
  Projection best;
  double distance = maxVerticalDistance;
  for (int face = 0; face < static_cast<int>(mFaces.size()); ++face) {
    const auto& points = mFaces[face].points;
    const glm::dvec3 a(points[0]), ab = glm::dvec3(points[1]) - a, ac = glm::dvec3(points[2]) - a;
    const glm::dvec3 p = glm::dvec3(position) - a;
    const double area = ab.z * ac.x - ab.x * ac.z; // .y of the cross product
    const double u = (p.z * ac.x - p.x * ac.z) / area;
    const double v = (ab.z * p.x - ab.x * p.z) / area;
    constexpr double edgeTolerance = 1e-12;
    if (u < -edgeTolerance || v < -edgeTolerance || u + v > 1 + edgeTolerance) continue;
    const double height = std::clamp(a.y + ab.y * u + ac.y * v,
        double(std::min({points[0].y, points[1].y, points[2].y})),
        double(std::max({points[0].y, points[1].y, points[2].y})));
    const double gap = std::abs(height - position.y);
    if (gap > distance || (gap == distance && best.face >= 0)) continue;
    best = {face, {position.x, static_cast<float>(height), position.z}};
    distance = gap;
  }
  return best;
}

std::vector<glm::vec3> GroundNavigation::FindPath(glm::vec3 start, glm::vec3 end, float maxVerticalDistance) const {
  if (!Finite(start) || !Finite(end) || !std::isfinite(maxVerticalDistance) || maxVerticalDistance < 0) return {};
  const auto from = Project(start, maxVerticalDistance), to = Project(end, maxVerticalDistance);
  if (from.face < 0 || to.face < 0) return {};
  if (from.face == to.face) return from.point == to.point ? std::vector{from.point} : std::vector{from.point, to.point};

  struct State { double cost = std::numeric_limits<double>::infinity(); int previous = -1; int edge = -1; bool closed = false; };
  std::vector<State> states(mFaces.size());
  std::priority_queue<OpenFace, std::vector<OpenFace>, std::greater<>> open;
  const auto heuristic = [&](int face) { return glm::distance(mFaces[face].center, mFaces[to.face].center); };
  states[from.face].cost = 0;
  open.push({from.face, heuristic(from.face)});
  std::size_t visited = 0;
  while (!open.empty() && visited < MaxVisited) {
    const int current = open.top().face;
    open.pop();
    auto& state = states[current];
    if (state.closed) continue;
    state.closed = true;
    ++visited;
    if (current == to.face) break;
    const auto& face = mFaces[current];
    for (int i = 0; i < 3; ++i) {
      const int next = face.neighbors[i];
      if (next < 0 || states[next].closed) continue;
      const double cost = state.cost + glm::distance(face.center, mFaces[next].center);
      if (cost >= states[next].cost) continue;
      states[next] = {cost, current, i};
      open.push({next, cost + heuristic(next)});
    }
  }
  if (!states[to.face].closed) return {};
  std::vector<glm::vec3> path{to.point};
  for (int face = to.face; face != from.face; face = states[face].previous) {
    if (path.size() >= MaxWaypoints - 1) return {};
    const auto& step = states[face];
    const auto& points = mFaces[step.previous].points;
    const auto portal = (glm::dvec3(points[step.edge]) + glm::dvec3(points[(step.edge + 1) % 3])) * 0.5;
    const auto point = glm::vec3(portal);
    if (path.back() != point) path.push_back(point);
  }
  if (path.back() != from.point) path.push_back(from.point);
  std::ranges::reverse(path);
  return path;
}

std::vector<glm::vec3> GroundNavigation::FindClearPath(glm::vec3 start, glm::vec3 end, float maxVerticalDistance,
                                                       const SegmentCheck& check) const {
  if (!check || !Finite(start) || !Finite(end) || !std::isfinite(maxVerticalDistance) || maxVerticalDistance < 0) return {};
  const auto from = Project(start, maxVerticalDistance), to = Project(end, maxVerticalDistance);
  if (from.face < 0 || to.face < 0) return {};
  const double offset = double(start.y) - from.point.y;
  if (const auto clear = check(from.point, from.point, offset); !clear || !*clear) return {};
  if (from.face == to.face && from.point == to.point) return {from.point};

  // Search portal positions, not faces: different entrances into one face may
  // have entirely different visibility to its exits. Portals share a node only
  // across their own manifold edge, never at coincident positions on other faces.
  const int begin = static_cast<int>(mPortals.size()), goal = begin + 1;
  const auto point = [&](int id) { return id == begin ? from.point : id == goal ? to.point : mPortals[id].point; };
  const auto distance = [](glm::vec3 a, glm::vec3 b) { return glm::distance(glm::dvec3(a), glm::dvec3(b)); };
  struct State { double cost = std::numeric_limits<double>::infinity(); int previous = -1; bool closed = false; };
  std::vector<State> states(mPortals.size() + 2);
  std::priority_queue<OpenFace, std::vector<OpenFace>, std::greater<>> open;
  states[begin].cost = 0;
  open.push({begin, distance(from.point, to.point)});
  std::size_t visited = 0;
  while (!open.empty() && visited < MaxVisited) {
    const int current = open.top().face;
    open.pop();
    if (states[current].closed) continue;
    states[current].closed = true;
    ++visited;
    if (current == goal) break;
    const auto at = point(current);
    const auto connect = [&](int next) {
      if (next < 0 || states[next].closed) return true;
      const auto target = point(next);
      const double cost = states[current].cost + distance(at, target);
      if (cost >= states[next].cost) return true;
      const auto clear = check(at, target, offset);
      if (!clear) return false;
      if (*clear) {
        states[next] = {cost, current};
        open.push({next, cost + distance(target, to.point)});
      }
      return true;
    };
    const auto expand = [&](int face) {
      if (face == to.face && !connect(goal)) return false;
      for (int id : mFaces[face].portals) if (!connect(id)) return false;
      return true;
    };
    if (current == begin) {
      if (!expand(from.face)) return {};
    } else {
      const auto& faces = mPortals[current].faces;
      if (!expand(faces[0]) || !expand(faces[1])) return {};
    }
  }
  if (!states[goal].closed) return {};
  std::vector<glm::vec3> path{to.point};
  for (int id = states[goal].previous; id >= 0; id = states[id].previous) {
    const auto waypoint = point(id);
    if (waypoint == path.back()) continue;
    if (path.size() == MaxWaypoints) return {};
    path.push_back(waypoint);
  }
  std::ranges::reverse(path);
  return path;
}

std::vector<glm::vec3> GroundNavigation::FindLocalDetour(glm::vec3 start, glm::vec3 end,
                                                         float maxVerticalDistance, const SegmentCheck& check) const {
  if (!check || !Finite(start) || !Finite(end) || !std::isfinite(maxVerticalDistance) || maxVerticalDistance < 0) return {};
  const auto from = Project(start, maxVerticalDistance), to = Project(end, maxVerticalDistance);
  if (from.face < 0 || to.face < 0 || from.point == to.point) return {};
  constexpr unsigned MaxDetourCrossings = 8; // Across all three legs of one candidate.
  constexpr double tolerance = 1e-12;
  const auto horizontal = [](glm::vec3 p) { return glm::dvec2(p.x, p.z); };
  const auto cross = [](glm::dvec2 a, glm::dvec2 b) { return a.x * b.y - a.y * b.x; };
  const auto trace = [&](int& index, glm::dvec2 first, glm::dvec2 last, unsigned& crossings,
                         std::vector<glm::vec3>& candidate, int goalFace = -1) {
    // Use the rounded horizontal endpoint that will be passed to PhysX.
    if (!std::isfinite(last.x) || !std::isfinite(last.y) ||
        std::abs(last.x) > std::numeric_limits<float>::max() || std::abs(last.y) > std::numeric_limits<float>::max()) return false;
    last = glm::dvec2(glm::vec2(last));
    const auto direction = last - first;
    double progress = 0;
    int previous = -1;
    for (;;) {
      const auto& face = mFaces[index];
      const glm::dvec3 a(face.points[0]), ab = glm::dvec3(face.points[1]) - a, ac = glm::dvec3(face.points[2]) - a;
      const auto end = last - horizontal(face.points[0]);
      const double area = ab.z * ac.x - ab.x * ac.z;
      const double u = (end.y * ac.x - end.x * ac.z) / area;
      const double v = (ab.z * end.x - ab.x * end.y) / area;
      if (u >= -tolerance && v >= -tolerance && u + v <= 1 + tolerance) {
        // At an endpoint on a shared edge, the next leg can cross at t=0.
        // For the final point, accept the requested face only on its shared edge.
        if (goalFace >= 0 && index != goalFace) {
          const std::array<double, 3> edgeWeights{v, 1 - u - v, u};
          bool sharedEndpoint = false;
          for (int i = 0; i < 3; ++i)
            if (face.neighbors[i] == goalFace && std::abs(edgeWeights[i]) <= tolerance) sharedEndpoint = true;
          if (!sharedEndpoint) return false;
        }
        const double height = std::clamp(a.y + ab.y * u + ac.y * v,
            double(std::min({face.points[0].y, face.points[1].y, face.points[2].y})),
            double(std::max({face.points[0].y, face.points[1].y, face.points[2].y})));
        const glm::vec3 point(last.x, height, last.y);
        if (candidate.back() != point) candidate.push_back(point);
        return true;
      }
      int exit = -1;
      double best = 1, edgeParameter = 0;
      bool ambiguous = false;
      for (int i = 0; i < 3; ++i) {
        const auto edgeStart = horizontal(face.points[i]);
        const auto edge = horizontal(face.points[(i + 1) % 3]) - edgeStart;
        const auto gap = edgeStart - first;
        const double denom = cross(direction, edge);
        // Upward face winding: the interior lies to the right of each edge.
        if (denom >= 0) continue;
        const double t = cross(gap, edge) / denom, w = cross(gap, direction) / denom;
        if (t < progress - tolerance || t > 1 || w < -tolerance || w > 1 + tolerance) continue;
        if (exit >= 0 && std::abs(t - best) <= tolerance) { ambiguous = true; continue; }
        if (exit < 0 || t < best) { exit = i; best = t; edgeParameter = w; ambiguous = false; }
      }
      if (exit < 0 || ambiguous || edgeParameter <= tolerance || edgeParameter >= 1 - tolerance ||
          crossings == MaxDetourCrossings) return false;
      const int next = face.neighbors[exit];
      if (next < 0 || next == previous) return false;
      const auto p = glm::dvec3(face.points[exit]), q = glm::dvec3(face.points[(exit + 1) % 3]);
      const auto join = glm::vec3(p + edgeParameter * (q - p));
      if (candidate.back() != join) candidate.push_back(join);
      ++crossings;
      progress = best;
      previous = index;
      index = next;
    }
  };
  const auto first = horizontal(from.point), last = horizontal(to.point);
  const auto delta = last - first;
  if (delta == glm::dvec2(0)) return {};
  const auto lateral = glm::normalize(glm::dvec2(-delta.y, delta.x));
  const double offset = double(start.y) - from.point.y;
  for (const double width : {0.5, 1.0, 2.0, 4.0}) {
    for (const double side : {1.0, -1.0}) {
      const auto shift = lateral * (width * side);
      const auto shiftedStart = first + shift, shiftedEnd = last + shift;
      std::vector<glm::vec3> candidate{from.point};
      unsigned crossings = 0;
      int face = from.face;
      if (!trace(face, first, shiftedStart, crossings, candidate) || candidate.back() == from.point ||
          !trace(face, horizontal(candidate.back()), shiftedEnd, crossings, candidate) ||
          horizontal(candidate.back()) == last ||
          !trace(face, horizontal(candidate.back()), last, crossings, candidate, to.face)) continue;
      candidate.back() = to.point;
      bool valid = true;
      for (std::size_t i = 1; i < candidate.size(); ++i) {
        const auto clear = check(candidate[i - 1], candidate[i], offset);
        if (!clear) return {}; // Shared query budget exhausted.
        if (!*clear) { valid = false; break; }
      }
      if (valid) return candidate;
    }
  }
  return {};
}

} // namespace navigation
