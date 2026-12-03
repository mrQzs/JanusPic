#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRectF>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <utility>
#include <vector>

namespace janus::ai::detail {

struct OcrTextBox {
    QRectF rect;
    double score = 0.0;
};

struct OcrDecodedLine {
    QString text;
    double score = 0.0;
};

// Extract connected-component text boxes from a DBNet probability map and sort
// them in strict reading order (top-to-bottom line bands, left-to-right within each band).
inline std::vector<OcrTextBox> extractOcrTextBoxes(const float* probMap,
                                                   int mapW, int mapH,
                                                   int srcW, int srcH) {
    std::vector<OcrTextBox> boxes;
    if (!probMap || mapW <= 0 || mapH <= 0 || srcW <= 0 || srcH <= 0)
        return boxes;

    std::vector<uint8_t> visited(static_cast<size_t>(mapW) * static_cast<size_t>(mapH), 0);
    const double scaleX = double(srcW) / double(mapW);
    const double scaleY = double(srcH) / double(mapH);

    for (int y = 0; y < mapH; ++y) {
        for (int x = 0; x < mapW; ++x) {
            const size_t startIdx = static_cast<size_t>(y) * mapW + x;
            const float startProb = probMap[startIdx];
            if (visited[startIdx] || !std::isfinite(startProb) || startProb < 0.3f) continue;

            int minX = x, maxX = x, minY = y, maxY = y;
            double probSum = 0.0;
            int count = 0;
            std::queue<std::pair<int, int>> q;
            q.push({x, y});
            visited[startIdx] = 1;
            while (!q.empty()) {
                const auto [cx, cy] = q.front();
                q.pop();
                minX = std::min(minX, cx);
                maxX = std::max(maxX, cx);
                minY = std::min(minY, cy);
                maxY = std::max(maxY, cy);
                const float curProb = probMap[static_cast<size_t>(cy) * mapW + cx];
                probSum += std::isfinite(curProb) ? double(std::clamp(curProb, 0.0f, 1.0f)) : 0.0;
                ++count;
                static constexpr int dx[4] = {1, -1, 0, 0};
                static constexpr int dy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    const int nx = cx + dx[d];
                    const int ny = cy + dy[d];
                    if (nx < 0 || nx >= mapW || ny < 0 || ny >= mapH) continue;
                    const size_t nIdx = static_cast<size_t>(ny) * mapW + nx;
                    const float nProb = probMap[nIdx];
                    if (!visited[nIdx] && std::isfinite(nProb) && nProb >= 0.3f) {
                        visited[nIdx] = 1;
                        q.push({nx, ny});
                    }
                }
            }
            const int bw = maxX - minX + 1;
            const int bh = maxY - minY + 1;
            const double avgProb = count > 0 ? probSum / count : 0.0;
            if (bw < 3 || bh < 3 || avgProb < 0.5) continue;

            // DBNet shrinks ground-truth boxes; unclip outward proportional to short edge.
            const double pad = std::max(2.0, std::min(double(bw), double(bh)) * 0.35);
            const double ox1 = std::clamp((minX - pad) * scaleX, 0.0, double(srcW));
            const double oy1 = std::clamp((minY - pad) * scaleY, 0.0, double(srcH));
            const double ox2 = std::clamp((maxX + 1 + pad) * scaleX, 0.0, double(srcW));
            const double oy2 = std::clamp((maxY + 1 + pad) * scaleY, 0.0, double(srcH));
            if (ox2 - ox1 >= 4.0 && oy2 - oy1 >= 4.0)
                boxes.push_back({QRectF(ox1, oy1, ox2 - ox1, oy2 - oy1), avgProb});
        }
    }

    std::sort(boxes.begin(), boxes.end(), [](const OcrTextBox& a, const OcrTextBox& b) {
        if (a.rect.top() != b.rect.top()) return a.rect.top() < b.rect.top();
        return a.rect.left() < b.rect.left();
    });
    size_t bandStart = 0;
    while (bandStart < boxes.size()) {
        const double anchorTop = boxes[bandStart].rect.top();
        const double anchorH = boxes[bandStart].rect.height();
        size_t bandEnd = bandStart + 1;
        while (bandEnd < boxes.size()) {
            const double tol = std::min(anchorH, boxes[bandEnd].rect.height()) * 0.5;
            if (boxes[bandEnd].rect.top() - anchorTop > tol) break;
            ++bandEnd;
        }
        std::sort(boxes.begin() + static_cast<ptrdiff_t>(bandStart),
                  boxes.begin() + static_cast<ptrdiff_t>(bandEnd),
                  [](const OcrTextBox& a, const OcrTextBox& b) {
                      if (a.rect.left() != b.rect.left()) return a.rect.left() < b.rect.left();
                      return a.rect.top() < b.rect.top();
                  });
        bandStart = bandEnd;
    }
    return boxes;
}

// CTC greedy decoding over [seqLen, numClasses] logits. Index 0 is the CTC blank token.
inline OcrDecodedLine decodeCtcGreedy(const float* logits, int seqLen, int numClasses,
                                      const QStringList& charset, double fallbackScore) {
    if (!logits || seqLen <= 0 || numClasses <= 1)
        return {QString(), fallbackScore};

    QString decoded;
    int prevIdx = 0;
    double confSum = 0.0;
    int confCount = 0;
    for (int t = 0; t < seqLen; ++t) {
        const float* step = logits + static_cast<size_t>(t) * numClasses;
        int bestIdx = 0;
        float bestVal = std::isfinite(step[0]) ? step[0] : -1e30f;
        for (int c = 1; c < numClasses; ++c) {
            if (std::isfinite(step[c]) && step[c] > bestVal) {
                bestVal = step[c];
                bestIdx = c;
            }
        }
        if (bestIdx != 0 && bestIdx != prevIdx && bestIdx < charset.size()) {
            decoded += charset.at(bestIdx);
            confSum += std::isfinite(bestVal) ? std::clamp(double(bestVal), 0.0, 1.0) : 0.0;
            ++confCount;
        }
        prevIdx = bestIdx;
    }
    const QString trimmed = decoded.trimmed();
    const double score = confCount > 0 ? confSum / confCount : fallbackScore;
    return {trimmed, score};
}

inline QByteArray serializeOcrLinesJson(const QJsonArray& outLines) {
    return QJsonDocument(QJsonObject{
        {QStringLiteral("protocol"), 4},
        {QStringLiteral("lines"), outLines},
    }).toJson(QJsonDocument::Compact);
}

}  // namespace janus::ai::detail
