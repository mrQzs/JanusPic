# FrameCache 命中与 prefetch 覆盖场景(2026-07-07,片P3)

> 工具:`tPerfBenchmark.exe` / Release / vs-x64-opencv / 12.6MP png16 噪声
> fixture(P2 论证其解码耗时对真实内容较稳,~118ms 直解)。
> 本片目的:07-06 基线痛点解读第 6 条留白——「预读对体验的实际覆盖待
> FrameCache/prefetch 场景补测后才能下结论」。本片补该证据链。
> 计时语义:**open() 调用 → currentImage 可用**(泵事件循环,5ms 粒度,含
> QThreadPool worker 调度与 GUI 线程回投),即用户感知的翻页延迟;
> prefetch/settle 场景的预读等待(qWait 1500ms)是场景前置,不计入计时
> (手工计时循环,不经 benchImage——经它会把等待算进中位,表格失真)。
> 适用边界:单文件反复开关的受控场景,非真实浏览的多图轮换与缓存逐出;
> 解码线程池 2 线程、缓存预算默认值;数值含事件泵 5ms 粒度的量化误差。

## 数据(中位 ms,3 次采样)

| 场景 | 中位 ms | 语义 |
|---|---|---|
| cache/open-miss-png16-noise | 113.2 | invalidate 后 open:无预读的翻页感知延迟 |
| cache/open-hit-png16-noise | 0.0 | 重复 open 同路径(重看同一张):缓存命中同步返回 |
| prefetch/settle-then-open-png16-noise | 0.0 | 预读落定后翻页:**0 次 loading 事件**(断言钉死) |
| prefetch/immediate-open-png16-noise | 113.7 | 预读提交后立即翻页:in-flight 去重共享解码 |

内存增量列:命中/预读场景帧驻 FrameCache,持有期增量无独立语义(~0 或
n/a),本片不解读。

## 结论

1. **「预读覆盖 png16 解码延迟」成立**(本受控场景内):预读落定后翻页
   感知延迟 0ms(泵粒度下不可测),且 3+1 次全部未走 loading 事件——
   命中为同步路径的证据是事件行为,非仅计时。
2. **预读中途翻页不劣化**:prefetch 提交后立即 open,感知延迟 113.7ms ≈
   miss 的 113.2ms——in-flight 去重让 open 挂上已在飞的解码,**不产生
   双解码**(若双解码,该行会显著高于 miss)。预读最坏情况 = 无预读,
   收益单调非负。
3. **miss 113.2ms 与直解 117.6ms 同量级**(P2 decode/png16-noise;两数
   来自不同场景组/不同 CoreContext,非控制变量对照——Codex 复核收窄):
   未见会话层(线程调度 + 事件回投 + 泵粒度)引入显著额外开销的迹象,
   翻页延迟由解码主导的判断成立;「可忽略」级别的断言需同组控制变量
   对照才能下。
4. 结合 P2:png16 解码 120~180ms 区间对真实内容较稳,「预读领先翻页节奏
   ~200ms 即可覆盖」是基于该区间的**工程估算**(本片只测了 1500ms 落定
   与 0ms 两端,未做 lead-time 扫描矩阵——Codex 复核收窄);当前 2 线程
   池下「当前图 + 预读下一张」的设计预算与该估算相容。UI 级翻页延迟
   (含渲染)仍待 harness(基线待办)。

## TDD 记录

红:settle 场景故意缺 prefetch(直接 open),`settleLoading == 0` 断言
FAIL(4 次全走 loading)——验证断言能甄别「预读未覆盖」;绿:补
prefetch + 1500ms 落定等待(≈直解中位 10× 余量)后通过。miss/hit 场景
以 qFatal 守卫前置(hit 必须同步命中,否则场景前置被破坏即中止)。
