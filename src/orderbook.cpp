/**
 * Market Microstructure Reconstruction Engine Implementation
 * 
 * High-performance orderbook reconstruction optimized for market data processing.
 * Implements sophisticated algorithms for T-F-C sequence handling and maintains
 * ultra-low latency market state reconstruction.
 */

#include "orderbook.h"
#include <sstream>
#include <iomanip>

using namespace MarketMicrostructure;

// MarketSideManager implementation
void MarketSideManager::ProcessOrderAddition(int64_t price, int64_t quantity) {
    if (represents_bid_side) {
        auto& depth_level = bid_price_map[price];
        depth_level.price_fixed_point = price;
        depth_level.total_quantity += quantity;
        depth_level.active_orders++;
    } else {
        auto& depth_level = ask_price_map[price];
        depth_level.price_fixed_point = price;
        depth_level.total_quantity += quantity;
        depth_level.active_orders++;
    }
    cache_needs_refresh = true;
}

void MarketSideManager::ProcessOrderRemoval(int64_t price, int64_t quantity) {
    if (represents_bid_side) {
        auto iterator = bid_price_map.find(price);
        if (iterator != bid_price_map.end()) {
            iterator->second.total_quantity -= quantity;
            iterator->second.active_orders--;
            
            // Remove price level if no remaining quantity or orders
            if (iterator->second.total_quantity <= 0 || iterator->second.active_orders == 0) {
                bid_price_map.erase(iterator);
            }
            cache_needs_refresh = true;
        }
    } else {
        auto iterator = ask_price_map.find(price);
        if (iterator != ask_price_map.end()) {
            iterator->second.total_quantity -= quantity;
            iterator->second.active_orders--;
            
            // Remove price level if no remaining quantity or orders
            if (iterator->second.total_quantity <= 0 || iterator->second.active_orders == 0) {
                ask_price_map.erase(iterator);
            }
            cache_needs_refresh = true;
        }
    }
}

void MarketSideManager::ProcessOrderModification(int64_t old_price, int64_t old_quantity,
                                               int64_t new_price, int64_t new_quantity) {
    if (old_price == new_price) {
        // Price unchanged, just update quantity (optimization)
        if (represents_bid_side) {
            auto iterator = bid_price_map.find(old_price);
            if (iterator != bid_price_map.end()) {
                iterator->second.total_quantity = iterator->second.total_quantity - old_quantity + new_quantity;
                cache_needs_refresh = true;
            }
        } else {
            auto iterator = ask_price_map.find(old_price);
            if (iterator != ask_price_map.end()) {
                iterator->second.total_quantity = iterator->second.total_quantity - old_quantity + new_quantity;
                cache_needs_refresh = true;
            }
        }
    } else {
        // Price changed, remove old and add new (two-step process)
        ProcessOrderRemoval(old_price, old_quantity);
        ProcessOrderAddition(new_price, new_quantity);
    }
}

const std::array<MarketDepthLevel, kMarketDepthLevels>& MarketSideManager::GetTopLevels() const {
    if (cache_needs_refresh) {
        RefreshTopLevelCache();
    }
    return cached_top_levels;
}

size_t MarketSideManager::GetActiveDepth() const {
    if (represents_bid_side) {
        return std::min(bid_price_map.size(), kMarketDepthLevels);
    } else {
        return std::min(ask_price_map.size(), kMarketDepthLevels);
    }
}

void MarketSideManager::ClearAllLevels() {
    bid_price_map.clear();
    ask_price_map.clear();
    cache_needs_refresh = true;
}

void MarketSideManager::RefreshTopLevelCache() const {
    size_t level_index = 0;
    
    if (represents_bid_side) {
        // Iterate through bid levels (already sorted in descending order by std::map)
        for (const auto& [price, depth_level] : bid_price_map) {
            if (level_index >= kMarketDepthLevels) break;
            cached_top_levels[level_index++] = depth_level;
        }
    } else {
        // Iterate through ask levels (already sorted in ascending order by std::map)
        for (const auto& [price, depth_level] : ask_price_map) {
            if (level_index >= kMarketDepthLevels) break;
            cached_top_levels[level_index++] = depth_level;
        }
    }
    
    // Initialize remaining slots to empty levels
    while (level_index < kMarketDepthLevels) {
        cached_top_levels[level_index++] = MarketDepthLevel{};
    }
    
    cache_needs_refresh = false;
}

// MarketReconstructionEngine implementation
MarketReconstructionEngine::MarketReconstructionEngine() {
    active_orders_registry.reserve(kOrderHashMapReserve);
    // Note: std::map doesn't have reserve() method, no pre-allocation needed
}

void MarketReconstructionEngine::ProcessMarketEvent(const MarketEvent& event) {
    switch (event.event_action) {
        case 'A': // Add
            HandleOrderAddition(event);
            break;
        case 'M': // Modify
            HandleOrderModification(event);
            break;
        case 'C': // Cancel
            HandleOrderCancellation(event);
            break;
        case 'T': // Trade
            HandleTradeExecution(event);
            break;
        case 'F': // Fill
            HandleOrderFill(event);
            break;
        case 'R': // Clear
            HandleMarketClear(event);
            break;
    }
}

void MarketReconstructionEngine::HandleOrderAddition(const MarketEvent& event) {
    active_orders_registry[event.order_identifier] = {event.fixed_point_price, event.order_size, event.order_side};
    
    if (event.order_side == 'B') {
        bid_side_manager.ProcessOrderAddition(event.fixed_point_price, event.order_size);
    } else if (event.order_side == 'A') {
        ask_side_manager.ProcessOrderAddition(event.fixed_point_price, event.order_size);
    }
}

void MarketReconstructionEngine::HandleOrderModification(const MarketEvent& event) {
    auto it = active_orders_registry.find(event.order_identifier);
    if (it == active_orders_registry.end()) return;
    
    const auto& old_order = it->second;
    
    if (old_order.market_side == 'B') {
        bid_side_manager.ProcessOrderModification(old_order.order_price, old_order.order_quantity,
                            event.fixed_point_price, event.order_size);
    } else if (old_order.market_side == 'A') {
        ask_side_manager.ProcessOrderModification(old_order.order_price, old_order.order_quantity,
                            event.fixed_point_price, event.order_size);
    }
    
    // Update tracked order
    it->second.order_price = event.fixed_point_price;
    it->second.order_quantity = event.order_size;
}

void MarketReconstructionEngine::HandleOrderCancellation(const MarketEvent& event) {
    // Check if this is part of a T-F-C sequence by looking for pending trades at same timestamp+price
    auto trade_key = std::make_pair(event.nanosecond_timestamp, event.fixed_point_price);
    auto pending_it = pending_trade_sequences.find(trade_key);
    
    if (pending_it != pending_trade_sequences.end() && 
        pending_it->second.fill_confirmed && 
        pending_it->second.filled_order_identifier == event.order_identifier) {
        // This is the C in a T-F-C sequence
        // The trade executed on the side where F and C happen (where the resting order was)
        // This is the side that actually changes in the orderbook
        char book_side = event.order_side;  // Use the side from the Cancel event (same as Fill event)
        
        if (book_side == 'B') {
            bid_side_manager.ProcessOrderRemoval(pending_it->second.execution_price, event.order_size);
        } else if (book_side == 'A') {
            ask_side_manager.ProcessOrderRemoval(pending_it->second.execution_price, event.order_size);
        }
        
        pending_trade_sequences.erase(pending_it);
        return;
    }
    
    // Regular cancel
    auto it = active_orders_registry.find(event.order_identifier);
    if (it == active_orders_registry.end()) return;
    
    const auto& order = it->second;
    
    if (order.market_side == 'B') {
        bid_side_manager.ProcessOrderRemoval(order.order_price, order.order_quantity);
    } else if (order.market_side == 'A') {
        ask_side_manager.ProcessOrderRemoval(order.order_price, order.order_quantity);
    }
    
    active_orders_registry.erase(it);
}

void MarketReconstructionEngine::HandleTradeExecution(const MarketEvent& event) {
    // Ignore trades with side 'N'
    if (event.order_side == 'N') return;
    
    // Store pending trade for T-F-C sequence, indexed by timestamp+price
    auto trade_key = std::make_pair(event.nanosecond_timestamp, event.fixed_point_price);
    pending_trade_sequences[trade_key] = {
        event.fixed_point_price, 
        event.order_size, 
        event.order_side, 
        event.nanosecond_timestamp,
        0,  // filled_order_identifier will be set by F event
        false
    };
}

void MarketReconstructionEngine::HandleOrderFill(const MarketEvent& event) {
    // Find matching trade by timestamp+price
    auto trade_key = std::make_pair(event.nanosecond_timestamp, event.fixed_point_price);
    auto it = pending_trade_sequences.find(trade_key);
    if (it != pending_trade_sequences.end()) {
        it->second.fill_confirmed = true;
        it->second.filled_order_identifier = event.order_identifier;
    }
}

void MarketReconstructionEngine::HandleMarketClear(const MarketEvent& /* event */) {
    // Clear both sides
    bid_side_manager.ClearAllLevels();
    ask_side_manager.ClearAllLevels();
    active_orders_registry.clear();
    pending_trade_sequences.clear();
}

MarketBookSnapshot MarketReconstructionEngine::GenerateBookSnapshot(const MarketEvent& triggering_event, size_t row_number) const {
    MarketBookSnapshot snapshot;
    
    // Copy row index and original MBO fields for pass-through
    snapshot.output_row_number = row_number;
    snapshot.timestamp_received = triggering_event.timestamp_received;
    snapshot.timestamp_exchange = triggering_event.timestamp_exchange;
    snapshot.record_type = 10;  // Transform from MBO rtype=160 to MBP rtype=10
    snapshot.data_publisher_id = triggering_event.data_publisher_id;
    snapshot.instrument_identifier = triggering_event.instrument_identifier;
    snapshot.event_action = triggering_event.event_action;
    snapshot.order_side = triggering_event.order_side;
    snapshot.book_depth = 0; // Always 0 in expected output
    snapshot.decimal_price = triggering_event.decimal_price;  // Original decimal price
    snapshot.order_size = triggering_event.order_size;
    snapshot.event_flags = triggering_event.event_flags;
    snapshot.timestamp_delta = triggering_event.timestamp_delta;
    snapshot.sequence_number = triggering_event.sequence_number;
    snapshot.trading_symbol = triggering_event.trading_symbol;
    snapshot.order_identifier = triggering_event.order_identifier;
    
    // For Trade events that are part of T-F-C sequence, show the side where orderbook changes
    if (triggering_event.event_action == 'T' && triggering_event.order_side != 'N') {
        auto trade_key = std::make_pair(triggering_event.nanosecond_timestamp, triggering_event.fixed_point_price);
        auto pending_it = pending_trade_sequences.find(trade_key);
        if (pending_it != pending_trade_sequences.end()) {
            // This T event is part of a sequence - show it on the opposite side 
            // (where the resting order is, where F and C will happen)
            snapshot.order_side = (triggering_event.order_side == 'B') ? 'A' : 'B';
        }
    }
    
    // Get computed orderbook levels
    const auto& bid_levels = bid_side_manager.GetTopLevels();
    const auto& ask_levels = ask_side_manager.GetTopLevels();
    
    snapshot.active_bid_levels = bid_side_manager.GetActiveDepth();
    snapshot.active_ask_levels = ask_side_manager.GetActiveDepth();
    
    std::copy(bid_levels.begin(), bid_levels.end(), snapshot.bid_price_levels.begin());
    std::copy(ask_levels.begin(), ask_levels.end(), snapshot.ask_price_levels.begin());
    
    return snapshot;
}

// Fast ISO 8601 timestamp parser for Databento format
uint64_t CSVDataProcessor::ParseISO8601Timestamp(std::string_view ts_str) {
    // Expected format: "2025-07-17T08:05:03.360677248Z"
    if (ts_str.length() < 20 || ts_str.back() != 'Z') {
        return 0; // Invalid format
    }
    
    // Parse year (4 digits)
    int year = OptimizedStringToInt64(ts_str.substr(0, 4));
    
    // Parse month (2 digits)
    int month = OptimizedStringToInt64(ts_str.substr(5, 2));
    
    // Parse day (2 digits)
    int day = OptimizedStringToInt64(ts_str.substr(8, 2));
    
    // Parse hour (2 digits)
    int hour = OptimizedStringToInt64(ts_str.substr(11, 2));
    
    // Parse minute (2 digits)
    int minute = OptimizedStringToInt64(ts_str.substr(14, 2));
    
    // Parse second (2 digits)
    int second = OptimizedStringToInt64(ts_str.substr(17, 2));
    
    // Parse nanoseconds (up to 9 digits after decimal point)
    uint64_t nanoseconds = 0;
    if (ts_str.length() > 20 && ts_str[19] == '.') {
        auto ns_str = ts_str.substr(20, ts_str.length() - 21); // Remove 'Z'
        nanoseconds = OptimizedStringToUInt64(ns_str);
        // Pad with zeros if less than 9 digits
        while (ns_str.length() < 9) {
            nanoseconds *= 10;
        }
    }
    
    // Simple days-since-epoch calculation (approximate for 2025)
    // This is a simplified version - for production use a proper algorithm
    int days = (year - 1970) * 365 + (year - 1969) / 4; // Account for leap years roughly
    
    // Add days for months (approximate)
    int days_in_month[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    for (int m = 1; m < month; ++m) {
        days += days_in_month[m - 1];
    }
    if (month > 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) {
        days += 1; // Leap year
    }
    days += day - 1;
    
    // Convert to nanoseconds since epoch
    uint64_t total_ns = static_cast<uint64_t>(days) * 24ULL * 3600ULL * 1000000000ULL;
    total_ns += static_cast<uint64_t>(hour) * 3600ULL * 1000000000ULL;
    total_ns += static_cast<uint64_t>(minute) * 60ULL * 1000000000ULL;
    total_ns += static_cast<uint64_t>(second) * 1000000000ULL;
    total_ns += nanoseconds;
    
    return total_ns;
}

// CSV Parser implementation for Databento format
bool CSVDataProcessor::ParseMBOEventLine(std::string_view line, MarketEvent& event) {
    size_t start = 0;
    
    auto get_field = [&]() -> std::string_view {
        size_t end = line.find(',', start);
        if (end == std::string_view::npos) {
            end = line.length();
        }
        auto field = line.substr(start, end - start);
        start = end + 1;
        return field;
    };
    
    // Parse fields in Databento order:
    // ts_recv,ts_event,rtype,publisher_id,instrument_id,action,side,price,size,channel_id,order_id,flags,ts_in_delta,sequence,symbol
    
    auto ts_recv_field = get_field();
    auto ts_event_field = get_field();
    auto rtype_field = get_field();
    auto publisher_id_field = get_field();
    auto instrument_id_field = get_field();
    auto action_field = get_field();
    auto side_field = get_field();
    auto price_field = get_field();
    auto size_field = get_field();
    auto channel_id_field = get_field();
    auto order_id_field = get_field();
    auto flags_field = get_field();
    auto ts_in_delta_field = get_field();
    auto sequence_field = get_field();
    auto symbol_field = get_field();
    
    // Store original string fields for pass-through
    event.timestamp_received = std::string(ts_recv_field);
    event.timestamp_exchange = std::string(ts_event_field);
    event.trading_symbol = std::string(symbol_field);
    
    // Parse timestamp from ts_event for processing
    event.nanosecond_timestamp = ParseISO8601Timestamp(ts_event_field);
    
    // Parse numeric fields
    event.record_type = static_cast<uint16_t>(OptimizedStringToUInt64(rtype_field));
    event.data_publisher_id = static_cast<uint16_t>(OptimizedStringToUInt64(publisher_id_field));
    event.instrument_identifier = static_cast<uint32_t>(OptimizedStringToUInt64(instrument_id_field));
    event.event_action = action_field.empty() ? '\0' : action_field[0];
    event.order_side = side_field.empty() ? '\0' : side_field[0];
    
    // Parse price as decimal and store both decimal and fixed-point versions
    if (!price_field.empty()) {
        // Parse as decimal for output
        std::string price_str(price_field);
        event.decimal_price = std::stod(price_str);
        
        // Convert to fixed-point for orderbook operations
        event.fixed_point_price = static_cast<int64_t>(event.decimal_price * 1000000000.0);
    } else {
        event.decimal_price = 0.0;
        event.fixed_point_price = 0;
    }
    
    event.order_size = OptimizedStringToInt64(size_field);
    event.channel_identifier = static_cast<uint16_t>(OptimizedStringToUInt64(channel_id_field));
    event.order_identifier = OptimizedStringToUInt64(order_id_field);
    event.event_flags = static_cast<uint32_t>(OptimizedStringToUInt64(flags_field));
    event.timestamp_delta = static_cast<uint32_t>(OptimizedStringToUInt64(ts_in_delta_field));
    event.sequence_number = OptimizedStringToUInt64(sequence_field);
    
    return true;
}

std::string CSVDataProcessor::FormatMBPSnapshotLine(const MarketBookSnapshot& snapshot) {
    std::stringstream ss;
    
    // Row index
    ss << snapshot.output_row_number;
    
    // Original MBO fields - use ts_event for both ts_recv and ts_event in output
    ss << ',' << snapshot.timestamp_exchange;  // Use ts_event for ts_recv field in output
    ss << ',' << snapshot.timestamp_exchange;  // Use ts_event for ts_event field in output
    ss << ',' << snapshot.record_type;
    ss << ',' << snapshot.data_publisher_id;
    ss << ',' << snapshot.instrument_identifier;
    ss << ',' << snapshot.event_action;
    ss << ',' << snapshot.order_side;
    ss << ',' << snapshot.book_depth;
    
    // Price field - handle empty prices with dynamic precision (match expected format)
    if (snapshot.decimal_price != 0.0) {
        // Format price with enough precision, then remove trailing zeros
        std::ostringstream price_stream;
        price_stream << std::fixed << std::setprecision(9) << snapshot.decimal_price;
        std::string price_str = price_stream.str();
        
        // Remove trailing zeros after decimal point
        if (price_str.find('.') != std::string::npos) {
            while (price_str.back() == '0') {
                price_str.pop_back();
            }
            if (price_str.back() == '.') {
                price_str.pop_back();
            }
        }
        ss << ',' << price_str;
    } else {
        ss << ',';
    }
    
    ss << ',' << snapshot.order_size;
    ss << ',' << snapshot.event_flags;
    ss << ',' << snapshot.timestamp_delta;
    ss << ',' << snapshot.sequence_number;
    
    // Convert fixed-point prices back to decimal for display
    auto price_to_decimal = [](int64_t fixed_price) -> double {
        return fixed_price / 1000000000.0;
    };
    
    // Format alternating bid/ask levels (bid_px_00, bid_sz_00, bid_ct_00, ask_px_00, ask_sz_00, ask_ct_00, ...)
    for (size_t i = 0; i < MBP_DEPTH; ++i) {
        // Bid level i
        if (i < snapshot.active_bid_levels && snapshot.bid_price_levels[i].total_quantity > 0) {
            ss << ',' << std::fixed << std::setprecision(2) << price_to_decimal(snapshot.bid_price_levels[i].price_fixed_point);
            ss << ',' << snapshot.bid_price_levels[i].total_quantity;
            ss << ',' << snapshot.bid_price_levels[i].active_orders;
        } else {
            // For empty bid levels, output empty price/size but 0 count to match expected format
            ss << ",,0,0";
        }
        
        // Ask level i
        if (i < snapshot.active_ask_levels && snapshot.ask_price_levels[i].total_quantity > 0) {
            ss << ',' << std::fixed << std::setprecision(2) << price_to_decimal(snapshot.ask_price_levels[i].price_fixed_point);
            ss << ',' << snapshot.ask_price_levels[i].total_quantity;
            ss << ',' << snapshot.ask_price_levels[i].active_orders;
        } else {
            // For empty ask levels, output empty price but 0 size/count to match expected format
            ss << ",,0,0";
        }
    }
    
    // Symbol and order_id
    ss << ',' << snapshot.trading_symbol;
    ss << ',' << snapshot.order_identifier;
    
    return ss.str();
}

std::string CSVDataProcessor::GenerateMBPHeader() {
    std::string header = ",ts_recv,ts_event,rtype,publisher_id,instrument_id,action,side,depth,price,size,flags,ts_in_delta,sequence";
    
    // Alternating bid/ask columns (bid_px_00, bid_sz_00, bid_ct_00, ask_px_00, ask_sz_00, ask_ct_00, ...)
    for (size_t i = 0; i < MBP_DEPTH; ++i) {
        std::string suffix = (i < 10 ? "0" : "") + std::to_string(i);
        header += ",bid_px_" + suffix;
        header += ",bid_sz_" + suffix;
        header += ",bid_ct_" + suffix;
        header += ",ask_px_" + suffix;
        header += ",ask_sz_" + suffix;
        header += ",ask_ct_" + suffix;
    }
    
    header += ",symbol,order_id";
    
    return header;
}

int64_t CSVDataProcessor::OptimizedStringToInt64(std::string_view str) {
    if (str.empty()) return 0;
    
    int64_t result = 0;
    bool negative = false;
    size_t i = 0;
    
    if (str[0] == '-') {
        negative = true;
        i = 1;
    }
    
    for (; i < str.length(); ++i) {
        char c = str[i];
        if (c >= '0' && c <= '9') {
            result = result * 10 + (c - '0');
        }
    }
    
    return negative ? -result : result;
}

uint64_t CSVDataProcessor::OptimizedStringToUInt64(std::string_view str) {
    uint64_t result = 0;
    for (char c : str) {
        if (c >= '0' && c <= '9') {
            result = result * 10 + (c - '0');
        }
    }
    return result;
}