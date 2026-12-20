#pragma once

#include <tess/core/detail/dense_map.h>
#include <tess/core/fail_fast.h>

#include <algorithm>
#include <atomic>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace tess {

/// A local state qualified by a non-recycled domain lifetime identity.
struct NavigationLocation {
  std::uint64_t domain = 0;
  std::uint64_t node = 0;
  auto operator<=>(const NavigationLocation&) const noexcept = default;
};

namespace detail {
/// Mix both full-width identities before reducing to a bucket index.
struct NavigationHash {
  auto operator()(NavigationLocation at) const noexcept -> std::uint64_t {
    return mix64(mix64(at.domain) ^ at.node);
  }
};
}  // namespace detail

/// Availability is separate from endpoint membership and edge cost.
enum class NavigationAvailability : std::uint8_t {
  Legal,
  Blocked,
  Unavailable,
  Invalid,
  Overflow,
};

/// An original directed local edge, including during reverse enumeration.
struct NavigationLocalEdge {
  std::uint64_t from = 0;
  std::uint64_t to = 0;
  std::uint64_t id = 0;
  std::uint64_t cost = 0;
  std::uint64_t key = 0;
  NavigationAvailability availability = NavigationAvailability::Legal;
};

/// Checked directed attachment; geometry and opaque key meaning are host owned.
struct NavigationConnection {
  NavigationLocation from{};
  NavigationLocation to{};
  std::uint64_t id = 0;
  std::uint64_t cost = 0;
  std::uint64_t key = 0;
  NavigationAvailability availability = NavigationAvailability::Legal;
};

/// A retained selected transition; local identity includes its domain and
/// original source node.
struct NavigationTransition : NavigationConnection {
  bool connection = false;
};

/**
 * Immutable indexed domain interface, retained by composition snapshots.
 *
 * Implementations must keep all transitively referenced data frozen, including
 * runtime policy. No mutation through other aliases is allowed while retained.
 * Each edge lookup returns one candidate, not a hidden whole adjacency scan.
 * Reverse enumeration returns the ORIGINAL forward edge and its forward cost.
 * Membership includes unavailable nodes; availability describes current data.
 * Callbacks and their allocation/time costs are outside the query work bound.
 * Instances have unique lifetime IDs within one linked image; copying is
 * prohibited.
 */
class NavigationDomain {
 public:
  NavigationDomain() : identity_(next_identity_.fetch_add(1)) {
    if (identity_ == 0 ||
        identity_ == std::numeric_limits<std::uint64_t>::max())
      detail::fail_fast("NavigationDomain identity space exhausted");
  }
  virtual ~NavigationDomain() = default;
  NavigationDomain(const NavigationDomain&) = delete;
  NavigationDomain& operator=(const NavigationDomain&) = delete;
  [[nodiscard]] auto identity() const noexcept -> std::uint64_t {
    return identity_;
  }
  [[nodiscard]] auto location(std::uint64_t node) const noexcept
      -> NavigationLocation {
    return {identity_, node};
  }
  [[nodiscard]] virtual auto valid() const noexcept -> bool { return true; }
  [[nodiscard]] virtual auto contains(std::uint64_t node) const noexcept
      -> bool = 0;
  [[nodiscard]] virtual auto availability(std::uint64_t node) const
      -> NavigationAvailability = 0;
  [[nodiscard]] virtual auto degree(std::uint64_t node, bool reverse) const
      -> std::size_t = 0;
  [[nodiscard]] virtual auto edge(std::uint64_t node, std::size_t cursor,
                                  bool reverse) const
      -> NavigationLocalEdge = 0;
  [[nodiscard]] virtual auto complete() const noexcept -> bool = 0;

 private:
  friend class NavigationSnapshot;
  // A reservation hint only. Custom domains need not enumerate their nodes.
  virtual auto node_bound() const noexcept -> std::optional<std::size_t> {
    return std::nullopt;
  }

  inline static std::atomic<std::uint64_t> next_identity_{1};
  std::uint64_t identity_;
};

/**
 * Owns a finite directed graph; construction is explicit unbudgeted
 * preparation.
 *
 * Edges may be parallel and zero cost; IDs must be unique within this domain.
 * Invalid endpoints, duplicate IDs and reserved UINT64_MAX costs invalidate the
 * graph. Storage is immutable after construction. No spatial meaning is
 * inferred.
 */
class NavigationGraph final : public NavigationDomain {
 public:
  NavigationGraph(std::size_t nodes, std::vector<NavigationLocalEdge> edges,
                  bool complete = true)
      : edges_(std::move(edges)),
        forward_(nodes),
        reverse_(nodes),
        complete_(complete) {
    detail::DenseSet<std::uint64_t> ids;
    ids.reserve(edges_.size());
    for (std::size_t i = 0; i < edges_.size(); ++i) {
      const auto& e = edges_[i];
      if (e.from >= nodes || e.to >= nodes ||
          e.cost == std::numeric_limits<std::uint64_t>::max() ||
          !ids.try_emplace(e.id).second) {
        valid_ = false;
        continue;
      }
      forward_[static_cast<std::size_t>(e.from)].push_back(i);
      reverse_[static_cast<std::size_t>(e.to)].push_back(i);
      if (e.availability == NavigationAvailability::Unavailable)
        complete_ = false;
    }
  }
  [[nodiscard]] auto valid() const noexcept -> bool override { return valid_; }
  [[nodiscard]] auto contains(std::uint64_t node) const noexcept
      -> bool override {
    return valid_ && node < forward_.size();
  }
  [[nodiscard]] auto availability(std::uint64_t node) const
      -> NavigationAvailability override {
    return contains(node) ? NavigationAvailability::Legal
                          : NavigationAvailability::Invalid;
  }
  [[nodiscard]] auto degree(std::uint64_t node, bool reverse) const
      -> std::size_t override {
    return contains(node) ? (reverse ? reverse_ : forward_)[node].size() : 0;
  }
  [[nodiscard]] auto edge(std::uint64_t node, std::size_t cursor,
                          bool reverse) const -> NavigationLocalEdge override {
    if (!contains(node))
      return {.availability = NavigationAvailability::Invalid};
    const auto& indices = (reverse ? reverse_ : forward_)[node];
    if (cursor >= indices.size())
      return {.availability = NavigationAvailability::Invalid};
    return edges_[indices[cursor]];
  }
  [[nodiscard]] auto complete() const noexcept -> bool override {
    return complete_;
  }

 private:
  auto node_bound() const noexcept -> std::optional<std::size_t> override {
    return forward_.size();
  }

  std::vector<NavigationLocalEdge> edges_;
  std::vector<std::vector<std::size_t>> forward_, reverse_;
  bool complete_;
  bool valid_ = true;
};

/// First preparation failure, inspected before an invalid snapshot is queried.
enum class NavigationPreparationError : std::uint8_t {
  None,
  NullDomain,
  InvalidDomain,
  DuplicateDomain,
  InvalidConnectionFrom,
  InvalidConnectionTo,
  ReservedConnectionCost,
  DuplicateConnectionId,
};

/**
 * Compact first-failure diagnostic, owned by its immutable snapshot.
 *
 * Domain errors index the supplied domain vector; connection errors index the
 * supplied connection vector. The ID is the domain identity or connection ID
 * respectively (zero for a null domain). None uses index SIZE_MAX and ID zero.
 * Domain validation precedes connection validation, each in input order.
 */
struct NavigationPreparationDiagnostic {
  NavigationPreparationError reason = NavigationPreparationError::None;
  std::size_t index = std::numeric_limits<std::size_t>::max();
  std::uint64_t id = 0;
};

/**
 * Owns domain leases and explicit connections for one immutable policy
 * snapshot.
 *
 * Construction validates and indexes attachments outside query budgets. Replace
 * the snapshot for ANY content/topology/residency/profile change. Identity
 * equality, not a caller-reused revision or address, decides retained
 * freshness. Domains retain native storage. Endpoints need membership, not
 * residency, so unavailable connections remain expressible. Geometry validation
 * is the host's responsibility. Broad openings use multiple identified endpoint
 * pairs. Direct degree/edge calls require a valid snapshot and a member
 * location; edge additionally requires cursor < degree(location, reverse).
 * Query drivers establish these preconditions before enumerating edges.
 */
class NavigationSnapshot {
 public:
  explicit NavigationSnapshot(
      std::vector<std::shared_ptr<const NavigationDomain>> domains,
      std::vector<NavigationConnection> connections = {},
      std::uint64_t profile = 0)
      : connections_(std::move(connections)), profile_(profile) {
    domains_.reserve(domains.size());
    for (std::size_t i = 0; i < domains.size(); ++i) {
      auto& domain = domains[i];
      if (!domain) {
        reject(NavigationPreparationError::NullDomain, i, 0);
        continue;
      }
      const auto id = domain->identity();
      if (!domain->valid())
        reject(NavigationPreparationError::InvalidDomain, i, id);
      complete_ = complete_ && domain->complete();
      if (node_bound_) {
        const auto count = domain->node_bound();
        const auto max = std::numeric_limits<std::size_t>::max();
        if (count)
          *node_bound_ += std::min(*count, max - *node_bound_);
        else
          node_bound_.reset();
      }
      if (!domains_.try_emplace(id, std::move(domain)).second)
        reject(NavigationPreparationError::DuplicateDomain, i, id);
    }
    detail::DenseSet<std::uint64_t> ids;
    ids.reserve(connections_.size());
    for (std::size_t i = 0; i < connections_.size(); ++i) {
      const auto& e = connections_[i];
      auto error = NavigationPreparationError::None;
      if (!contains(e.from))
        error = NavigationPreparationError::InvalidConnectionFrom;
      else if (!contains(e.to))
        error = NavigationPreparationError::InvalidConnectionTo;
      else if (e.cost == std::numeric_limits<std::uint64_t>::max())
        error = NavigationPreparationError::ReservedConnectionCost;
      else if (!ids.try_emplace(e.id).second)
        error = NavigationPreparationError::DuplicateConnectionId;
      if (error != NavigationPreparationError::None) {
        reject(error, i, e.id);
        continue;
      }
      if (e.availability == NavigationAvailability::Unavailable)
        complete_ = false;
    }
    if (valid_) {
      forward_.build(connections_, false);
      reverse_.build(connections_, true);
    }
  }
  [[nodiscard]] auto valid() const noexcept -> bool { return valid_; }
  /// First rejected input; the returned reference lives with this snapshot.
  [[nodiscard]] auto diagnostic() const noexcept
      -> const NavigationPreparationDiagnostic& {
    return diagnostic_;
  }
  [[nodiscard]] auto complete() const noexcept -> bool { return complete_; }
  [[nodiscard]] auto profile() const noexcept -> std::uint64_t {
    return profile_;
  }
  [[nodiscard]] auto contains(NavigationLocation at) const noexcept -> bool {
    const auto found = lookup(at.domain);
    return found && found->contains(at.node);
  }
  [[nodiscard]] auto availability(NavigationLocation at) const
      -> NavigationAvailability {
    const auto found = lookup(at.domain);
    return !found ? NavigationAvailability::Invalid
                  : found->availability(at.node);
  }
  [[nodiscard]] auto degree(NavigationLocation at, bool reverse) const
      -> std::size_t {
    const auto* domain = lookup(at.domain);
    const auto& index = reverse ? reverse_ : forward_;
    const auto* row = index.rows.find(at);
    const auto extra = row ? row->count : 0;
    const auto local = domain->degree(at.node, reverse);
    return local > std::numeric_limits<std::size_t>::max() - extra
               ? std::numeric_limits<std::size_t>::max()
               : local + extra;
  }
  [[nodiscard]] auto edge(NavigationLocation at, std::size_t cursor,
                          bool reverse) const -> NavigationTransition {
    const auto* domain = lookup(at.domain);
    const auto local = domain->degree(at.node, reverse);
    if (cursor < local) {
      const auto e = domain->edge(at.node, cursor, reverse);
      return {{domain->location(e.from), domain->location(e.to), e.id, e.cost,
               e.key, e.availability},
              false};
    }
    const auto& index = reverse ? reverse_ : forward_;
    return {connections_[index.indices[index.rows.find(at)->offset +
                                       (cursor - local)]],
            true};
  }

 private:
  // A standalone grid or graph probes the same identity for every endpoint.
  // Keep the membership check even when the snapshot has only one domain.
  auto lookup(std::uint64_t id) const noexcept -> const NavigationDomain* {
    if (domains_.size() == 1) {
      const auto& [identity, domain] = *domains_.begin();
      return identity == id ? domain.get() : nullptr;
    }
    const auto* domain = domains_.find(id);
    return domain ? domain->get() : nullptr;
  }

  void reject(NavigationPreparationError reason, std::size_t index,
              std::uint64_t id) noexcept {
    valid_ = false;
    if (diagnostic_.reason == NavigationPreparationError::None)
      diagnostic_ = {reason, index, id};
  }
  friend class NavigationQuery;
  std::optional<std::size_t> node_bound_{0};
  NavigationPreparationDiagnostic diagnostic_{};
  // Compressed rows retain input order, including parallel connections.
  struct Adjacency {
    struct Row {
      std::size_t offset = 0;
      std::size_t count = 0;
    };
    detail::DenseMap<NavigationLocation, Row, detail::NavigationHash> rows;
    std::vector<std::size_t> indices;

    void build(const std::vector<NavigationConnection>& edges, bool reverse) {
      rows.reserve(edges.size());
      indices.resize(edges.size());
      for (const auto& e : edges)
        ++rows.try_emplace(reverse ? e.to : e.from).first->count;
      std::size_t end = 0;
      for (const auto& entry : rows) {
        auto& row = *rows.find(entry.first);
        end += row.count;
        row.offset = end;
      }
      // Fill backwards so each row finishes with its start offset.
      for (auto i = edges.size(); i != 0; --i) {
        const auto& e = edges[i - 1];
        auto& row = *rows.find(reverse ? e.to : e.from);
        indices[--row.offset] = i - 1;
      }
    }
  };
  detail::DenseMap<std::uint64_t, std::shared_ptr<const NavigationDomain>>
      domains_;
  std::vector<NavigationConnection> connections_;
  Adjacency forward_, reverse_;
  std::uint64_t profile_;
  bool valid_ = true;
  bool complete_ = true;
};
}  // namespace tess
