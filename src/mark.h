#pragma once

// The executable icon and the XAML footer share this 64-unit design.
inline constexpr wchar_t winStartPlusMark[] = LR"icon(
<Viewbox xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Stretch="Uniform">
  <Canvas Width="64" Height="64">
    <Border Width="64" Height="64" CornerRadius="13">
      <Border.Background>
        <LinearGradientBrush StartPoint="0.35,0" EndPoint="0.65,1">
          <GradientStop Color="#383C45" Offset="0"/>
          <GradientStop Color="#22252C" Offset="0.4"/>
          <GradientStop Color="#14161C" Offset="1"/>
        </LinearGradientBrush>
      </Border.Background>
    </Border>
    <Border Canvas.Left="10" Canvas.Top="10" Width="20" Height="20" CornerRadius="4" Background="White"/>
    <Border Canvas.Left="34" Canvas.Top="10" Width="20" Height="20" CornerRadius="4" Background="White"/>
    <Border Canvas.Left="10" Canvas.Top="34" Width="20" Height="20" CornerRadius="4" Background="White"/>
    <Path Canvas.Left="34" Canvas.Top="34"
          Data="M9,0 H11 Q13,0 13,2 V7 H18 Q20,7 20,9 V11 Q20,13 18,13 H13 V18 Q13,20 11,20 H9 Q7,20 7,18 V13 H2 Q0,13 0,11 V9 Q0,7 2,7 H7 V2 Q7,0 9,0 Z">
      <Path.Fill>
        <LinearGradientBrush StartPoint="0,0" EndPoint="0,1">
          <GradientStop Color="#BEFF2A" Offset="0"/>
          <GradientStop Color="#8AF800" Offset="1"/>
        </LinearGradientBrush>
      </Path.Fill>
    </Path>
  </Canvas>
</Viewbox>
)icon";
