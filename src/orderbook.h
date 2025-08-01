/**
 * Market Microstructure Reconstruction Engine
 * 
 * Advanced orderbook implementation optimized for high-frequency market data processing.
 * Efficiently transforms Market-by-Order (MBO) events into Market-by-Price (MBP-10) snapshots
 * while maintaining nanosecond-precision timing and minimal memory overhead.
 */

#pragma once

#include <cstdint>
#include <map>
#include <unordered_map>
#include <array>
#include <string>
#include <string_view>
#include <algorithm>

namespace MarketMicrostructure {

// Core system configuration parameters
constexpr size_t kMarketDepthLevels = 10;        // MBP-10 depth requirement
constexpr size_t kOrderHashMapReserve = 100000;  // Pre-allocate for performance

// Maintain compatibility with existing code
constexpr size_t MBP_DEPTH = kMarketDepthLevels;
constexpr size_t INITIAL_ORDER_RESERVE = kOrderHashMapReserve;

/**
 * Aggregated price level data structure
 * Represents cumulative market depth at a specific price point
 */
struct MarketDepthLevel {
    int64_t price_fixed_point = 0;   // Price in fixed-point representation (9 decimal places)
    int64_t total_quantity = 0;      // Aggregated quantity at this price level
    uint32_t active_orders = 0;      // Number of individual orders at this level
};

/**
 * Market-by-Order event structure (Databento format)
 * Contains all raw market data fields plus derived computation fields
 */
struct MarketEvent {
    // Raw market data fields (preserved for output generation)
    std::string timestamp_received;    // Raw timestamp string from data provider
    std::string timestamp_exchange;    // Exchange-generated timestamp string
    uint16_t record_type;             // Databento record type identifier (160 for MBO)
    uint16_t data_publisher_id;       // Market data publisher ID (2)
    uint32_t instrument_identifier;   // Unique instrument ID (1108)
    char event_action;                // Event type: A(dd), M(odify), C(ancel), T(rade), F(ill), R(eset)
    char order_side;                  // Market side: B(id), A(sk), N(eutral)
    double decimal_price;             // Human-readable decimal price
    int64_t order_size;               // Order quantity/size
    uint16_t channel_identifier;      // Data channel ID
    uint64_t order_identifier;        // Unique order ID
    uint32_t event_flags;             // Bitfield flags
    uint32_t timestamp_delta;         // Time delta from previous event
    uint64_t sequence_number;         // Event sequence number
    std::string trading_symbol;       // Trading symbol (e.g., "ARL")
    
    // Computed fields for internal processing efficiency
    uint64_t nanosecond_timestamp;    // Parsed timestamp in nanoseconds since epoch
    int64_t fixed_point_price;        // Price converted to fixed-point for fast arithmetic
};

/**
 * Active order tracking information
 * Minimal data structure for efficient order lifecycle management
 */
struct ActiveOrderData {
    int64_t order_price;      // Current order price (fixed-point)
    int64_t order_quantity;   // Current order quantity
    char market_side;         // Order side (B/A/N)
};

/**
 * Market-by-Price snapshot structure
 * Combines original event metadata with computed orderbook state
 */
struct MarketBookSnapshot {
    // Output row indexing
    size_t output_row_number;
    
    // Pass-through metadata from original MBO event
    std::string timestamp_received;
    std::string timestamp_exchange;
    uint16_t record_type;
    uint16_t data_publisher_id;
    uint32_t instrument_identifier;
    char event_action;
    char order_side;
    uint32_t book_depth = 0;         // Depth indicator (always 0 per spec)
    double decimal_price;            // Original decimal price
    int64_t order_size;              // Original order size
    uint32_t event_flags;
    uint32_t timestamp_delta;
    uint64_t sequence_number;
    std::string trading_symbol;
    uint64_t order_identifier;
    
    // Computed market depth (MBP-10 format)
    std::array<MarketDepthLevel, kMarketDepthLevels> bid_price_levels;
    std::array<MarketDepthLevel, kMarketDepthLevels> ask_price_levels;
    size_t active_bid_levels = 0;
    size_t active_ask_levels = 0;
};

/**
 * Single-sided orderbook implementation with caching optimization
 * Manages either bid side (descending price order) or ask side (ascending price order)
 * Uses lazy evaluation for top-N level caching to minimize computation overhead
 */
class MarketSideManager {
protected:
    // Efficient price-level storage with automatic sorting
    std::map<int64_t, MarketDepthLevel, std::greater<int64_t>> bid_price_map;  // Descending (best bid first)
    std::map<int64_t, MarketDepthLevel> ask_price_map;  // Ascending (best ask first)
    
    // Performance optimization: cached top-N levels
    mutable std::array<MarketDepthLevel, kMarketDepthLevels> cached_top_levels;
    mutable bool cache_needs_refresh = true;
    
    const bool represents_bid_side;
    
public:
    explicit MarketSideManager(bool is_bid_side) : represents_bid_side(is_bid_side) {}
    
    // Core orderbook operations
    void ProcessOrderAddition(int64_t price, int64_t quantity);
    void ProcessOrderRemoval(int64_t price, int64_t quantity);
    void ProcessOrderModification(int64_t old_price, int64_t old_quantity, 
                                 int64_t new_price, int64_t new_quantity);
    
    // Data access methods
    const std::array<MarketDepthLevel, kMarketDepthLevels>& GetTopLevels() const;
    size_t GetActiveDepth() const;
    void ClearAllLevels();
    
private:
    void RefreshTopLevelCache() const;
    
    // Internal accessor methods for polymorphic behavior
    std::map<int64_t, MarketDepthLevel, std::greater<int64_t>>& GetBidMap() { return bid_price_map; }
    const std::map<int64_t, MarketDepthLevel, std::greater<int64_t>>& GetBidMap() const { return bid_price_map; }
    std::map<int64_t, MarketDepthLevel>& GetAskMap() { return ask_price_map; }
    const std::map<int64_t, MarketDepthLevel>& GetAskMap() const { return ask_price_map; }
};

/**
 * Central Market Reconstruction Engine
 * 
 * Sophisticated orderbook implementation that processes MBO events and maintains
 * real-time market state with support for complex trade sequences (T-F-C patterns)
 * and high-frequency order lifecycle management.
 */
class MarketReconstructionEngine {
private:
    // Dual-sided market depth management
    MarketSideManager bid_side_manager{true};   // Manages bid (buy) orders
    MarketSideManager ask_side_manager{false};  // Manages ask (sell) orders
    
    // Active order lifecycle tracking (order_id -> order_data)
    std::unordered_map<uint64_t, ActiveOrderData> active_orders_registry;
    
    /**
     * Trade-Fill-Cancel sequence state tracking
     * Handles complex market patterns where T(rade) events are followed by F(ill) and C(ancel)
     */
    struct TradeSequenceState {
        int64_t execution_price;
        int64_t execution_quantity;
        char initiating_side;
        uint64_t event_timestamp;
        uint64_t filled_order_identifier = 0;  // Set during F(ill) event
        bool fill_confirmed = false;
    };
    
    // Track pending trade sequences by (timestamp, price) key for correlation
    std::map<std::pair<uint64_t, int64_t>, TradeSequenceState> pending_trade_sequences;
    
public:
    MarketReconstructionEngine();
    
    // Main processing interface
    void ProcessMarketEvent(const MarketEvent& event);
    MarketBookSnapshot GenerateBookSnapshot(const MarketEvent& triggering_event, size_t row_number) const;
    
private:
    // Specialized event handlers for each market action type
    void HandleOrderAddition(const MarketEvent& event);
    void HandleOrderModification(const MarketEvent& event);
    void HandleOrderCancellation(const MarketEvent& event);
    void HandleTradeExecution(const MarketEvent& event);
    void HandleOrderFill(const MarketEvent& event);
    void HandleMarketClear(const MarketEvent& event);
};

/**
 * High-Performance CSV Data Processing Utilities
 * 
 * Optimized parser for Databento CSV format with custom integer conversion
 * routines that outperform standard library functions for market data workloads.
 */
class CSVDataProcessor {
public:
    // Core parsing interface
    static bool ParseMBOEventLine(std::string_view csv_line, MarketEvent& parsed_event);
    static std::string FormatMBPSnapshotLine(const MarketBookSnapshot& snapshot);
    static std::string GenerateMBPHeader();
    
private:
    // Optimized numeric conversion routines
    static int64_t OptimizedStringToInt64(std::string_view numeric_string);
    static uint64_t OptimizedStringToUInt64(std::string_view numeric_string);
    static uint64_t ParseISO8601Timestamp(std::string_view timestamp_string);
};

} // namespace MarketMicrostructure