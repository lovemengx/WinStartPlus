#pragma once
#include "xaml.h"

namespace plusmenu::ui {
// 移动外层 PowerOptionsView，保留系统按钮、弹出菜单及其原生事件。
inline bool powerFirst(const Grid& footer, Changes& changes) {
    auto power = find(footer, L"PowerButton");
    auto user = find(footer, L"UserTile");
    if (!power || !user)
        return false;
    auto row = parent(power).try_as<Grid>();
    if (!row || parent(user).try_as<Grid>() != row)
        return false;
    int last = Grid::GetColumn(power);
    auto columns = row.ColumnDefinitions();
    if (last == 0)
        return Grid::GetColumn(user) > 0;
    if (last >= int(columns.Size()) || Grid::GetColumnSpan(power) != 1)
        return false;
    // 同步移动列宽和控件，让账户的伸缩列、间隔列和系统文件夹仍按原规则分配宽度。
    auto width = ColumnDefinition::WidthProperty();
    auto first = columns.GetAt(last).Width();
    for (int i = last; i > 0; --i)
        changes.put(columns.GetAt(i), width, box_value(columns.GetAt(i - 1).Width()));
    changes.put(columns.GetAt(0), width, box_value(first));
    for (auto element : row.Children()) {
        auto child = element.try_as<FE>();
        if (!child)
            continue;
        int column = Grid::GetColumn(child);
        if (column + Grid::GetColumnSpan(child) <= last)
            changes.put(child, Grid::ColumnProperty(), box_value(column + 1));
    }
    changes.put(power, Grid::ColumnProperty(), box_value(0));
    return true;
}
} // namespace plusmenu::ui
