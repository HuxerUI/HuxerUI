#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace huxerui {

enum class Axis {
  Horizontal,
  Vertical,
};

struct Point {
  float x = 0.0F;
  float y = 0.0F;

  constexpr Point& operator+=(Point other) noexcept {
    x += other.x;
    y += other.y;
    return *this;
  }

  constexpr Point& operator-=(Point other) noexcept {
    x -= other.x;
    y -= other.y;
    return *this;
  }

  constexpr Point& operator*=(float scalar) noexcept {
    x *= scalar;
    y *= scalar;
    return *this;
  }

  constexpr Point& operator/=(float scalar) noexcept {
    x /= scalar;
    y /= scalar;
    return *this;
  }

  friend constexpr Point operator+(Point left, Point right) noexcept {
    return left += right;
  }

  friend constexpr Point operator-(Point left, Point right) noexcept {
    return left -= right;
  }

  friend constexpr Point operator*(Point point, float scalar) noexcept {
    return point *= scalar;
  }

  friend constexpr Point operator*(float scalar, Point point) noexcept {
    return point *= scalar;
  }

  friend constexpr Point operator/(Point point, float scalar) noexcept {
    return point /= scalar;
  }

  bool operator==(const Point&) const = default;
};

struct Size {
  float width = 0.0F;
  float height = 0.0F;

  bool operator==(const Size&) const = default;
};

struct Rect {
  float x = 0.0F;
  float y = 0.0F;
  float width = 0.0F;
  float height = 0.0F;

  bool operator==(const Rect&) const = default;

  bool Contains(Point point) const noexcept {
    return point.x >= x && point.x <= x + width && point.y >= y && point.y <= y + height;
  }

  bool IsEmpty() const noexcept {
    return width <= 0.0F || height <= 0.0F;
  }

  bool Intersects(const Rect& other) const noexcept {
    return !IsEmpty() && !other.IsEmpty() && x < other.x + other.width && x + width > other.x &&
           y < other.y + other.height && y + height > other.y;
  }

  Rect Intersection(const Rect& other) const noexcept {
    const float left = std::max(x, other.x);
    const float top = std::max(y, other.y);
    const float right = std::min(x + width, other.x + other.width);
    const float bottom = std::min(y + height, other.y + other.height);
    return {
        left,
        top,
        std::max(0.0F, right - left),
        std::max(0.0F, bottom - top),
    };
  }
};

struct CornerRadii {
  float top_left = 0.0F;
  float top_right = 0.0F;
  float bottom_right = 0.0F;
  float bottom_left = 0.0F;

  CornerRadii() = default;
  CornerRadii(float value) : top_left(value), top_right(value), bottom_right(value), bottom_left(value) {}
  CornerRadii(float top_left, float top_right, float bottom_right, float bottom_left)
      : top_left(top_left), top_right(top_right), bottom_right(bottom_right), bottom_left(bottom_left) {}

  static CornerRadii Top(float value) noexcept {
    return {value, value, 0.0F, 0.0F};
  }

  bool IsUniform() const noexcept {
    return top_left == top_right && top_left == bottom_right && top_left == bottom_left;
  }

  bool operator==(const CornerRadii&) const = default;
};

struct Transform2D {
  float m11 = 1.0F;
  float m12 = 0.0F;
  float m21 = 0.0F;
  float m22 = 1.0F;
  float translate_x = 0.0F;
  float translate_y = 0.0F;

  bool operator==(const Transform2D&) const = default;

  bool IsIdentity() const noexcept {
    return m11 == 1.0F && m12 == 0.0F && m21 == 0.0F && m22 == 1.0F && translate_x == 0.0F &&
           translate_y == 0.0F;
  }

  Point Apply(Point point) const noexcept {
    return {
        m11 * point.x + m21 * point.y + translate_x,
        m12 * point.x + m22 * point.y + translate_y,
    };
  }

  std::optional<Point> Inverse(Point point) const noexcept {
    const float determinant = m11 * m22 - m12 * m21;
    if (!std::isfinite(determinant) || std::abs(determinant) <= 0.000001F) {
      return std::nullopt;
    }
    const float x = point.x - translate_x;
    const float y = point.y - translate_y;
    return Point{
        (m22 * x - m21 * y) / determinant,
        (-m12 * x + m11 * y) / determinant,
    };
  }
};

struct EdgeInsets {
  float top = 0.0F;
  float right = 0.0F;
  float bottom = 0.0F;
  float left = 0.0F;

  bool operator==(const EdgeInsets&) const = default;

  static constexpr EdgeInsets All(float value) noexcept {
    return {value, value, value, value};
  }

  static constexpr EdgeInsets Symmetric(float horizontal, float vertical) noexcept {
    return {vertical, horizontal, vertical, horizontal};
  }

  /// Insets only the top edge.
  static constexpr EdgeInsets Top(float value) noexcept {
    return {.top = value};
  }

  /// Insets only the right edge.
  static constexpr EdgeInsets Right(float value) noexcept {
    return {.right = value};
  }

  /// Insets only the bottom edge.
  static constexpr EdgeInsets Bottom(float value) noexcept {
    return {.bottom = value};
  }

  /// Insets only the left edge.
  static constexpr EdgeInsets Left(float value) noexcept {
    return {.left = value};
  }

  constexpr float Horizontal() const noexcept {
    return left + right;
  }

  constexpr float Vertical() const noexcept {
    return top + bottom;
  }
};

struct Constraints {
  float min_width = 0.0F;
  float max_width = std::numeric_limits<float>::infinity();
  float min_height = 0.0F;
  float max_height = std::numeric_limits<float>::infinity();

  bool operator==(const Constraints&) const = default;

  Size Constrain(Size size) const noexcept {
    return {
        std::clamp(size.width, min_width, max_width),
        std::clamp(size.height, min_height, max_height),
    };
  }

  float ConstrainWidth(float width) const noexcept {
    return std::clamp(width, min_width, max_width);
  }

  float ConstrainHeight(float height) const noexcept {
    return std::clamp(height, min_height, max_height);
  }

  bool HasBoundedWidth() const noexcept {
    return std::isfinite(max_width);
  }

  bool HasBoundedHeight() const noexcept {
    return std::isfinite(max_height);
  }

  Constraints Loose() const noexcept {
    return {0.0F, max_width, 0.0F, max_height};
  }

  Constraints LooseWidth() const noexcept {
    return {0.0F, max_width, min_height, max_height};
  }

  Constraints LooseHeight() const noexcept {
    return {min_width, max_width, 0.0F, max_height};
  }

  Constraints TightWidth(float width) const noexcept {
    const float constrained = ConstrainWidth(width);
    return {constrained, constrained, min_height, max_height};
  }

  Constraints TightHeight(float height) const noexcept {
    const float constrained = ConstrainHeight(height);
    return {min_width, max_width, constrained, constrained};
  }

  Constraints Deflate(EdgeInsets insets) const noexcept {
    const float horizontal = insets.Horizontal();
    const float vertical = insets.Vertical();
    return {
        std::max(0.0F, min_width - horizontal),
        std::max(0.0F, max_width - horizontal),
        std::max(0.0F, min_height - vertical),
        std::max(0.0F, max_height - vertical),
    };
  }
};

} // namespace huxerui
