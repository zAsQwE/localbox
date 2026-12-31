# Windows 10/11: download settings, no wizard pages and no Python prerequisite.
param([string]$Source = '', [switch]$Latest, [ValidateSet('', 'ru', 'en')][string]$Language = '')
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'windows-i18n.ps1')
if ($Language) { Set-LocalBoxLanguage $Language }
if (-not $Source) { $Source = Split-Path $PSScriptRoot -Parent }
$Source = [IO.Path]::GetFullPath($Source)
. (Join-Path $PSScriptRoot 'windows-process.ps1')
Add-Type -AssemblyName PresentationFramework, PresentationCore, WindowsBase, System.Windows.Forms
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class LocalBoxWindowTheme {
    [DllImport("dwmapi.dll")]
    public static extern int DwmSetWindowAttribute(IntPtr window, int attribute, ref int value, int size);
}
'@

[xml]$xaml = @'
<Window xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
        xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" Title="LocalBox"
        Width="960" Height="620" MinWidth="480" MinHeight="320" WindowStartupLocation="CenterScreen"
        FontFamily="Segoe UI" FontSize="14" Background="{DynamicResource Bg}" Foreground="{DynamicResource Fg}">
  <Window.Resources>
    <SolidColorBrush x:Key="Bg" Color="#F5F5F5"/>
    <SolidColorBrush x:Key="Field" Color="#FFFFFF"/>
    <SolidColorBrush x:Key="Fg" Color="#202124"/>
    <SolidColorBrush x:Key="Muted" Color="#626872"/>
    <SolidColorBrush x:Key="Border" Color="#C7CCD3"/>
    <SolidColorBrush x:Key="Hover" Color="#E6E9EF"/>
    <SolidColorBrush x:Key="Accent" Color="#2867C8"/>
    <SolidColorBrush x:Key="OnAccent" Color="#FFFFFF"/>
    <SolidColorBrush x:Key="Error" Color="#B3261E"/>
    <SolidColorBrush x:Key="Success" Color="#267139"/>
    <Style TargetType="Button">
      <Setter Property="Background" Value="{DynamicResource Field}"/>
      <Setter Property="Foreground" Value="{DynamicResource Fg}"/>
      <Setter Property="BorderBrush" Value="{DynamicResource Border}"/>
      <Setter Property="BorderThickness" Value="1"/>
      <Setter Property="Padding" Value="14,7"/>
      <Setter Property="Template">
        <Setter.Value>
          <ControlTemplate TargetType="Button">
            <Border x:Name="Face" Background="{TemplateBinding Background}" BorderBrush="{TemplateBinding BorderBrush}" BorderThickness="{TemplateBinding BorderThickness}" CornerRadius="3">
              <ContentPresenter Margin="{TemplateBinding Padding}" HorizontalAlignment="Center" VerticalAlignment="Center"/>
            </Border>
            <ControlTemplate.Triggers>
              <Trigger Property="IsMouseOver" Value="True"><Setter TargetName="Face" Property="Opacity" Value="0.85"/></Trigger>
              <Trigger Property="IsKeyboardFocused" Value="True"><Setter TargetName="Face" Property="BorderBrush" Value="{DynamicResource Accent}"/></Trigger>
              <Trigger Property="IsEnabled" Value="False"><Setter TargetName="Face" Property="Opacity" Value="0.5"/></Trigger>
            </ControlTemplate.Triggers>
          </ControlTemplate>
        </Setter.Value>
      </Setter>
    </Style>
    <Style TargetType="TextBox">
      <Setter Property="Background" Value="{DynamicResource Field}"/>
      <Setter Property="Foreground" Value="{DynamicResource Fg}"/>
      <Setter Property="CaretBrush" Value="{DynamicResource Fg}"/>
      <Setter Property="BorderBrush" Value="{DynamicResource Border}"/>
      <Setter Property="Padding" Value="8,7"/>
      <Setter Property="Template"><Setter.Value>
        <ControlTemplate TargetType="TextBox">
          <Border x:Name="Face" Background="{TemplateBinding Background}" BorderBrush="{TemplateBinding BorderBrush}" BorderThickness="1" CornerRadius="3">
            <ScrollViewer x:Name="PART_ContentHost" Margin="{TemplateBinding Padding}"/>
          </Border>
          <ControlTemplate.Triggers>
            <Trigger Property="IsKeyboardFocusWithin" Value="True"><Setter TargetName="Face" Property="BorderBrush" Value="{DynamicResource Accent}"/></Trigger>
            <Trigger Property="IsEnabled" Value="False"><Setter TargetName="Face" Property="Opacity" Value="0.5"/></Trigger>
          </ControlTemplate.Triggers>
        </ControlTemplate>
      </Setter.Value></Setter>
    </Style>
    <Style TargetType="CheckBox">
      <Setter Property="Foreground" Value="{DynamicResource Fg}"/>
      <Setter Property="Margin" Value="0,4,18,4"/>
      <Setter Property="Template"><Setter.Value>
        <ControlTemplate TargetType="CheckBox">
          <StackPanel Orientation="Horizontal">
            <Border x:Name="Box" Width="17" Height="17" VerticalAlignment="Center" Background="{DynamicResource Field}" BorderBrush="{DynamicResource Border}" BorderThickness="1" CornerRadius="2">
              <TextBlock x:Name="Tick" Text="✓" Visibility="Collapsed" Foreground="{DynamicResource OnAccent}" FontSize="13" HorizontalAlignment="Center" VerticalAlignment="Center"/>
            </Border>
            <ContentPresenter Margin="8,0,0,0" VerticalAlignment="Center"/>
          </StackPanel>
          <ControlTemplate.Triggers>
            <Trigger Property="IsChecked" Value="True"><Setter TargetName="Tick" Property="Visibility" Value="Visible"/><Setter TargetName="Box" Property="Background" Value="{DynamicResource Accent}"/></Trigger>
            <Trigger Property="IsKeyboardFocused" Value="True"><Setter TargetName="Box" Property="BorderBrush" Value="{DynamicResource Accent}"/></Trigger>
            <Trigger Property="IsEnabled" Value="False"><Setter Property="Opacity" Value="0.5"/></Trigger>
          </ControlTemplate.Triggers>
        </ControlTemplate>
      </Setter.Value></Setter>
    </Style>
    <Style x:Key="CertificateModeRadio" TargetType="{x:Type RadioButton}">
      <Setter Property="OverridesDefaultStyle" Value="True"/>
      <Setter Property="Foreground" Value="{DynamicResource Fg}"/>
      <Setter Property="Background" Value="{DynamicResource Bg}"/>
      <Setter Property="FocusVisualStyle" Value="{x:Null}"/>
      <Setter Property="Template"><Setter.Value>
        <ControlTemplate TargetType="RadioButton">
          <Border x:Name="Face" Background="{TemplateBinding Background}" BorderBrush="Transparent" BorderThickness="1" CornerRadius="3" Padding="2,3">
            <StackPanel Orientation="Horizontal">
              <Border x:Name="Circle" Width="17" Height="17" VerticalAlignment="Center" Background="{DynamicResource Field}" BorderBrush="{DynamicResource Border}" BorderThickness="1" CornerRadius="9">
                <Ellipse x:Name="Dot" Width="7" Height="7" Fill="{DynamicResource OnAccent}" Visibility="Collapsed" HorizontalAlignment="Center" VerticalAlignment="Center"/>
              </Border>
              <ContentPresenter Margin="8,0,0,0" VerticalAlignment="Center" RecognizesAccessKey="True" TextElement.Foreground="{TemplateBinding Foreground}"/>
            </StackPanel>
          </Border>
          <ControlTemplate.Triggers>
            <Trigger Property="IsChecked" Value="True"><Setter TargetName="Dot" Property="Visibility" Value="Visible"/><Setter TargetName="Circle" Property="Background" Value="{DynamicResource Accent}"/><Setter TargetName="Circle" Property="BorderBrush" Value="{DynamicResource Accent}"/><Setter TargetName="Face" Property="Background" Value="{DynamicResource Bg}"/></Trigger>
            <Trigger Property="IsMouseOver" Value="True"><Setter TargetName="Circle" Property="BorderBrush" Value="{DynamicResource Accent}"/><Setter TargetName="Face" Property="Background" Value="{DynamicResource Bg}"/></Trigger>
            <Trigger Property="IsKeyboardFocused" Value="True"><Setter TargetName="Face" Property="BorderBrush" Value="{DynamicResource Accent}"/><Setter TargetName="Face" Property="Background" Value="{DynamicResource Bg}"/></Trigger>
            <Trigger Property="IsEnabled" Value="False"><Setter Property="Opacity" Value="0.5"/></Trigger>
          </ControlTemplate.Triggers>
        </ControlTemplate>
      </Setter.Value></Setter>
    </Style>
    <Style TargetType="ComboBoxItem">
      <Setter Property="Foreground" Value="{DynamicResource Fg}"/>
      <Setter Property="Background" Value="{DynamicResource Field}"/>
      <Setter Property="Padding" Value="8"/>
      <Setter Property="Template"><Setter.Value>
        <ControlTemplate TargetType="ComboBoxItem">
          <Border x:Name="Face" Background="{TemplateBinding Background}" Padding="{TemplateBinding Padding}"><ContentPresenter/></Border>
          <ControlTemplate.Triggers>
            <Trigger Property="IsHighlighted" Value="True"><Setter TargetName="Face" Property="Background" Value="{DynamicResource Hover}"/></Trigger>
            <Trigger Property="IsSelected" Value="True"><Setter TargetName="Face" Property="Background" Value="{DynamicResource Accent}"/><Setter Property="Foreground" Value="{DynamicResource OnAccent}"/></Trigger>
          </ControlTemplate.Triggers>
        </ControlTemplate>
      </Setter.Value></Setter>
    </Style>
    <Style TargetType="ComboBox">
      <Setter Property="Foreground" Value="{DynamicResource Fg}"/>
      <Setter Property="Template"><Setter.Value>
        <ControlTemplate TargetType="ComboBox">
          <Grid>
            <ToggleButton Focusable="False" IsChecked="{Binding IsDropDownOpen, Mode=TwoWay, RelativeSource={RelativeSource TemplatedParent}}">
              <ToggleButton.Template><ControlTemplate TargetType="ToggleButton">
                <Border Background="{DynamicResource Field}" BorderBrush="{DynamicResource Border}" BorderThickness="1" CornerRadius="3">
                  <TextBlock Text="▾" Foreground="{DynamicResource Fg}" HorizontalAlignment="Right" Margin="0,0,10,0" VerticalAlignment="Center"/>
                </Border>
              </ControlTemplate></ToggleButton.Template>
            </ToggleButton>
            <ContentPresenter IsHitTestVisible="False" Content="{TemplateBinding SelectionBoxItem}" Margin="8,8,30,8" VerticalAlignment="Center"/>
            <Popup x:Name="PART_Popup" IsOpen="{TemplateBinding IsDropDownOpen}" Placement="Bottom" AllowsTransparency="True" Focusable="False">
              <Border Background="{DynamicResource Field}" BorderBrush="{DynamicResource Border}" BorderThickness="1" MinWidth="{Binding ActualWidth, RelativeSource={RelativeSource TemplatedParent}}">
                <ScrollViewer MaxHeight="250"><ItemsPresenter KeyboardNavigation.DirectionalNavigation="Contained"/></ScrollViewer>
              </Border>
            </Popup>
          </Grid>
          <ControlTemplate.Triggers><Trigger Property="IsEnabled" Value="False"><Setter Property="Opacity" Value="0.5"/></Trigger></ControlTemplate.Triggers>
        </ControlTemplate>
      </Setter.Value></Setter>
    </Style>
  </Window.Resources>
  <Viewbox Stretch="Uniform" StretchDirection="DownOnly" VerticalAlignment="Top">
  <Grid Margin="20,14" Width="880">
    <Grid.RowDefinitions><RowDefinition Height="Auto"/><RowDefinition Height="Auto"/><RowDefinition Height="Auto"/><RowDefinition Height="Auto"/></Grid.RowDefinitions>
    <DockPanel Margin="0,0,0,14">
      <StackPanel Orientation="Horizontal" DockPanel.Dock="Right" HorizontalAlignment="Right">
        <TextBlock Text="Language / Язык" VerticalAlignment="Center" Margin="0,0,8,0"/>
        <ComboBox x:Name="Language" Width="120">
          <ComboBoxItem Content="Русский" Tag="ru"/><ComboBoxItem Content="English" Tag="en"/>
        </ComboBox>
      </StackPanel>
      <TextBlock Text="LocalBox" FontSize="28" FontWeight="SemiBold"/>
    </DockPanel>
    <Grid x:Name="Settings" Grid.Row="1">
      <Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="24"/><ColumnDefinition Width="*"/></Grid.ColumnDefinitions>
      <StackPanel>
        <TextBlock Text="Куда скачать LocalBox" Margin="0,0,0,4"/>
        <DockPanel><Button x:Name="AppBrowse" Content="…" DockPanel.Dock="Right" Margin="8,0,0,0"/><TextBox x:Name="AppPath"/></DockPanel>
        <TextBlock Text="Зависимости и TTS" Margin="0,10,0,4"/>
        <DockPanel><Button x:Name="RuntimeBrowse" Content="…" DockPanel.Dock="Right" Margin="8,0,0,0"/><TextBox x:Name="RuntimePath"/></DockPanel>
        <TextBlock Text="Озвучка" FontWeight="SemiBold" Margin="0,14,0,6"/>
        <ComboBox x:Name="Tts" SelectedIndex="0">
          <ComboBoxItem Content="Piper — нейроголоса" Tag="piper"/><ComboBoxItem Content="Silero — русские нейроголоса" Tag="silero"/>
          <ComboBoxItem Content="Piper + Silero" Tag="both"/><ComboBoxItem Content="Без озвучки" Tag="none"/>
        </ComboBox>
        <UniformGrid x:Name="Voices" Columns="2" Margin="0,8,0,0"/>
        <TextBlock x:Name="TtsHint" Text="Скачаются только отмеченные голоса." Foreground="{DynamicResource Muted}" TextWrapping="Wrap" Margin="0,3,0,0"/>
        <TextBlock Text="Сертификат LocalBox" FontWeight="SemiBold" Margin="0,12,0,4"/>
        <RadioButton x:Name="GameOnly" Style="{StaticResource CertificateModeRadio}" GroupName="CertificateMode" Content="Только для игры (CA-файл)" IsChecked="True" Foreground="{DynamicResource Fg}" Margin="0,3,0,4"/>
        <RadioButton x:Name="Trust" Style="{StaticResource CertificateModeRadio}" GroupName="CertificateMode" Content="Добавить CA в системное хранилище" Foreground="{DynamicResource Fg}" Margin="0,3,0,4"/>
        <TextBlock Text="Без системной установки: скопируйте параметры запуска из лаунчера. Поддержка CA-файла зависит от сборки игры." Foreground="{DynamicResource Muted}" TextWrapping="Wrap" Margin="0,3,0,0"/>
      </StackPanel>
      <StackPanel Grid.Column="2">
        <CheckBox x:Name="Tmp3" Content="Патч Смертельной вечеринки 3" Margin="0,0,0,4"/>
        <TextBlock Text="Папка Trivia Murder Party 3" Margin="0,4,0,4"/>
        <DockPanel><Button x:Name="Tmp3Browse" Content="…" DockPanel.Dock="Right" Margin="8,0,0,0" IsEnabled="False"/><TextBox x:Name="Tmp3Path" IsEnabled="False"/></DockPanel>
        <TextBlock Text="Закрой игру. Оригинал сохранится для отката." Foreground="{DynamicResource Muted}" TextWrapping="Wrap" Margin="0,4,0,0"/>
        <CheckBox x:Name="Dodo" Content="Поддержка Додо Ре Ми" Margin="0,12,0,4"/>
        <TextBlock Text="Jackbox Party Pack 10 — необязательно" Margin="0,4,0,4"/>
        <DockPanel><Button x:Name="GameBrowse" Content="…" DockPanel.Dock="Right" Margin="8,0,0,0" IsEnabled="False"/><TextBox x:Name="GamePath" IsEnabled="False"/></DockPanel>
        <CheckBox x:Name="Cheat" Content="Папка с играми для читов" Margin="0,12,0,4"/>
        <TextBlock Text="Все Jackbox или отдельная игра" Margin="0,4,0,4"/>
        <DockPanel><Button x:Name="CheatBrowse" Content="…" DockPanel.Dock="Right" Margin="8,0,0,0" IsEnabled="False"/><TextBox x:Name="CheatPath" IsEnabled="False"/></DockPanel>
        <TextBlock Text="Без папки — поиск игр в Steam." Foreground="{DynamicResource Muted}" TextWrapping="Wrap" Margin="0,4,0,0"/>
      </StackPanel>
    </Grid>
    <ProgressBar x:Name="Progress" Grid.Row="2" Height="4" IsIndeterminate="True" Visibility="Hidden" Foreground="{DynamicResource Accent}" Background="{DynamicResource Field}" Margin="0,10,0,0"/>
    <DockPanel Grid.Row="3" Margin="0,12,0,0">
      <Button x:Name="Download" DockPanel.Dock="Right" Content="Скачать" Width="150" Background="{DynamicResource Accent}" Foreground="{DynamicResource OnAccent}" BorderBrush="{DynamicResource Accent}" Margin="12,0,0,0"/>
      <Button x:Name="Details" DockPanel.Dock="Right" Content="Журнал" Margin="12,0,0,0"/>
      <TextBlock x:Name="Status" Text="Зависимости и выбранные голоса скачаются автоматически." Foreground="{DynamicResource Muted}" TextWrapping="Wrap" VerticalAlignment="Center"/>
    </DockPanel>
  </Grid>
  </Viewbox>
</Window>
'@
$window = [Windows.Markup.XamlReader]::Load((New-Object Xml.XmlNodeReader $xaml))
$area = [Windows.SystemParameters]::WorkArea
$window.MinWidth = [Math]::Min(420, [Math]::Max(200, $area.Width - 24))
$window.MinHeight = [Math]::Min(340, [Math]::Max(200, $area.Height - 24))
$window.Width = [Math]::Min(960, [Math]::Max(200, $area.Width - 24))
$window.Height = [Math]::Min(620, [Math]::Max(200, $area.Height - 24))

function Fit-SetupScreen {
    $handle = [Windows.Interop.WindowInteropHelper]::new($window).Handle
    if ($handle -eq [IntPtr]::Zero) { return }
    $screen = [Windows.Forms.Screen]::FromHandle($handle).WorkingArea
    $presentation = [Windows.PresentationSource]::FromVisual($window)
    if (-not $presentation.CompositionTarget) { return }
    $transform = $presentation.CompositionTarget.TransformFromDevice
    $available = $transform.Transform([Windows.Point]::new($screen.Width, $screen.Height))
    $window.MinWidth = [Math]::Min(420, [Math]::Max(200, $available.X - 24))
    $window.MinHeight = [Math]::Min(340, [Math]::Max(200, $available.Y - 24))
    $window.MaxWidth = [Math]::Max($window.MinWidth, $available.X)
    $window.MaxHeight = [Math]::Max($window.MinHeight, $available.Y)
    if ($window.WindowState -eq 'Normal') {
        $window.Width = [Math]::Min($window.Width, $window.MaxWidth - 24)
        $window.Height = [Math]::Min($window.Height, $window.MaxHeight - 24)
    }
}
$ui = @{}
foreach ($name in @('Language','Settings','AppPath','AppBrowse','RuntimePath','RuntimeBrowse','Tts','Voices','TtsHint','Dodo','GamePath','GameBrowse','Tmp3','Tmp3Path','Tmp3Browse','Cheat','CheatPath','CheatBrowse','Trust','GameOnly','Details','Log','Progress','Download','Status')) { $ui[$name] = $window.FindName($name) }
$piperVoices = @{}
foreach ($voice in Get-LocalBoxPiperVoices) {
    $piperVoices[$voice.Id] = $voice
    $check = New-Object Windows.Controls.CheckBox
    $check.Tag = $voice.Id
    $check.IsChecked = $voice.Id -eq 'ru_RU-denis-medium'
    [void]$ui.Voices.Children.Add($check)
}
$logWindow = New-Object Windows.Window
$logWindow.Title = (T 'LocalBox — журнал установки')
$logWindow.Width = [Math]::Min(760, $area.Width - 24)
$logWindow.Height = [Math]::Min(400, $area.Height - 24)
$ui.Log = New-Object Windows.Controls.TextBox
$ui.Log.IsReadOnly = $true
$ui.Log.TextWrapping = 'Wrap'
$ui.Log.VerticalScrollBarVisibility = 'Auto'
$ui.Log.Margin = '12'
$logWindow.Content = $ui.Log
$script:closing = $false
$logWindow.Add_Closing({ param($sender, $eventArgs)
    if (-not $script:closing) { $eventArgs.Cancel = $true; $logWindow.Hide() }
})
function Show-SetupLog {
    if (-not $logWindow.Owner) { $logWindow.Owner = $window }
    $logWindow.Show()
    [void]$logWindow.Activate()
}
$ui.Details.Add_Click({ Show-SetupLog })
$script:running = $false
$script:installed = $null
$script:process = $null
$script:themeKey = ''
$script:logText = ''
$work = Join-Path ([IO.Path]::GetTempPath()) ('localbox-download-' + [guid]::NewGuid().ToString('N'))
$ui.AppPath.Text = Join-Path $env:LOCALAPPDATA 'Programs\LocalBox'
$script:defaultRuntime = Join-Path $ui.AppPath.Text 'runtime'
$ui.RuntimePath.Text = $script:defaultRuntime

function Set-Status([string]$Text, [string]$Kind = 'Muted') {
    $ui.Status.Text = $Text
    $ui.Status.SetResourceReference([Windows.Controls.TextBlock]::ForegroundProperty, $Kind)
}

function Update-Theme {
    $light = [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize', 'AppsUseLightTheme', 1)
    $dark = $light -eq 0
    $highContrast = [Windows.SystemParameters]::HighContrast
    $key = "$dark,$highContrast"
    if ($key -eq $script:themeKey) { return }
    $script:themeKey = $key
    $colors = if ($dark) {
        @{Bg='#202124'; Field='#2B2D31'; Fg='#F1F2F3'; Muted='#AEB4BD'; Border='#42474E'; Hover='#373B42'; Accent='#78A9F5'; OnAccent='#122443'; Error='#FFA59E'; Success='#93D9A7'}
    } else {
        @{Bg='#F5F5F5'; Field='#FFFFFF'; Fg='#202124'; Muted='#626872'; Border='#C7CCD3'; Hover='#E6E9EF'; Accent='#2867C8'; OnAccent='#FFFFFF'; Error='#B3261E'; Success='#267139'}
    }
    if ($highContrast) {
        $colors = @{Bg=[Windows.SystemColors]::WindowColor; Field=[Windows.SystemColors]::WindowColor; Fg=[Windows.SystemColors]::WindowTextColor;
                    Muted=[Windows.SystemColors]::WindowTextColor; Border=[Windows.SystemColors]::WindowTextColor; Hover=[Windows.SystemColors]::ControlColor;
                    Accent=[Windows.SystemColors]::HighlightColor; OnAccent=[Windows.SystemColors]::HighlightTextColor;
                    Error=[Windows.SystemColors]::WindowTextColor; Success=[Windows.SystemColors]::WindowTextColor}
    }
    foreach ($name in $colors.Keys) { $window.Resources[$name] = [Windows.Media.BrushConverter]::new().ConvertFromString([string]$colors[$name]) }
    $logWindow.Background = $window.Resources['Bg']
    $ui.Log.Background = $window.Resources['Field']
    $ui.Log.Foreground = $window.Resources['Fg']
    $ui.Log.CaretBrush = $window.Resources['Fg']
    $handle = [Windows.Interop.WindowInteropHelper]::new($window).Handle
    if ($handle -ne [IntPtr]::Zero) {
        $value = [int]$dark
        $result = [LocalBoxWindowTheme]::DwmSetWindowAttribute($handle, 20, [ref]$value, 4)
        if ($result -ne 0) { [void][LocalBoxWindowTheme]::DwmSetWindowAttribute($handle, 19, [ref]$value, 4) }
    }
}

function Load-GamePaths {
    try {
        $file = Join-Path $ui.AppPath.Text 'launcher\localbox-settings.json'
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { return }
        if ($script:loadedTarget -eq $ui.AppPath.Text) { return }
        $saved = Get-Content -LiteralPath $file -Raw -Encoding UTF8 | ConvertFrom-Json
        $ui.Tmp3Path.Text = [string]$saved.tmp3_path
        $ui.GamePath.Text = [string]$saved.jackbox10_path
        $ui.Dodo.IsChecked = [bool]$saved.dodo_render
        $ui.CheatPath.Text = [string]$saved.cheat_content_dir
        $ui.Cheat.IsChecked = [bool]$saved.cheat_content_dir
        $script:loadedTarget = $ui.AppPath.Text
    } catch { }
}

function Update-Options {
    $piper = $ui.Tts.SelectedItem.Tag -in @('piper', 'both')
    $ui.Voices.IsEnabled = $piper
    $ui.TtsHint.Text = if ($piper) { (T 'Скачаются только отмеченные голоса.') } elseif ($ui.Tts.SelectedItem.Tag -eq 'silero') { (T 'Скачаются все встроенные русские голоса.') } else { '' }
    $ui.Tmp3Path.IsEnabled = $ui.Tmp3.IsChecked -eq $true
    $ui.Tmp3Browse.IsEnabled = $ui.Tmp3.IsChecked -eq $true
    $ui.GamePath.IsEnabled = $ui.Dodo.IsChecked -eq $true
    $ui.GameBrowse.IsEnabled = $ui.Dodo.IsChecked -eq $true
    $ui.CheatPath.IsEnabled = $ui.Cheat.IsChecked -eq $true
    $ui.CheatBrowse.IsEnabled = $ui.Cheat.IsChecked -eq $true
}

# Retain source messages so repeated language changes never translate an English
# translation back as if it were a message identifier.
$script:localizedControls = [Collections.Generic.List[object]]::new()
function Register-LocalizedControls($Control) {
    if ($Control -is [Windows.Controls.TextBlock]) { $property = 'Text' }
    elseif ($Control -is [Windows.Controls.ContentControl] -and $Control.Content -is [string]) { $property = 'Content' }
    else { $property = $null }
    if ($property -and $Control.$property -match '[А-Яа-яЁё]' -and $Control.$property -notin @('Language / Язык', 'Русский')) {
        $script:localizedControls.Add(@{Control=$Control; Property=$property; Message=[string]$Control.$property})
    }
    foreach ($child in [Windows.LogicalTreeHelper]::GetChildren($Control)) {
        if ($child -is [Windows.DependencyObject]) { Register-LocalizedControls $child }
    }
}
function Apply-SetupLanguage {
    if ($script:running -or $script:installed) { return }
    Set-LocalBoxLanguage ([string]$ui.Language.SelectedItem.Tag)
    foreach ($entry in $script:localizedControls) { $entry.Control.($entry.Property) = T $entry.Message }
    foreach ($check in $ui.Voices.Children) { $check.Content = $piperVoices[$check.Tag].($env:LOCALBOX_LANGUAGE) }
    $logWindow.Title = T 'LocalBox — журнал установки'
    Update-Options
}

function Browse-Folder($Field) {
    $dialog = New-Object Windows.Forms.FolderBrowserDialog
    $dialog.SelectedPath = $Field.Text
    $dialog.ShowNewFolderButton = $true
    try { if ($dialog.ShowDialog() -eq [Windows.Forms.DialogResult]::OK) { $Field.Text = $dialog.SelectedPath } }
    finally { $dialog.Dispose() }
}

function Start-Download {
    if ($script:running) { return }
    if ($script:installed) {
        try { Start-Process -FilePath (Join-Path $script:installed 'start-server.bat') -ArgumentList '--gui' -WorkingDirectory $script:installed; $window.Close() }
        catch { Set-Status ((T 'Не удалось открыть LocalBox: ') + $_.Exception.Message) 'Error' }
        return
    }
    try {
        if (-not $ui.AppPath.Text.Trim() -or -not $ui.RuntimePath.Text.Trim()) { throw (T 'Укажите папки для LocalBox и зависимостей.') }
        $target = [IO.Path]::GetFullPath($ui.AppPath.Text.Trim())
        $runtime = [IO.Path]::GetFullPath($ui.RuntimePath.Text.Trim())
        $voices = @($ui.Voices.Children | Where-Object { $_.IsChecked } | ForEach-Object { $_.Tag })
        $tts = [string]$ui.Tts.SelectedItem.Tag
        if ($tts -in @('piper', 'both') -and $voices.Count -eq 0) { throw (T 'Выберите хотя бы один голос Piper.') }
        if (Test-Path -LiteralPath $target) {
            if (-not (Test-Path -LiteralPath $target -PathType Container)) { throw (T 'Путь LocalBox должен быть папкой.') }
            if ((Get-ChildItem -LiteralPath $target -Force | Select-Object -First 1) -and -not (Test-Path -LiteralPath (Join-Path $target 'server\server.js') -PathType Leaf)) {
                throw (T 'Выберите пустую папку или существующую установку LocalBox.')
            }
        }
        $game = if ($ui.Dodo.IsChecked) { $ui.GamePath.Text.Trim() } else { '' }
        if ($game -and -not (Test-Path -LiteralPath $game -PathType Container)) { throw (T 'Папка Jackbox 10 не найдена.') }
        $tmp3 = if ($ui.Tmp3.IsChecked) { $ui.Tmp3Path.Text.Trim() } else { '' }
        if ($ui.Tmp3.IsChecked) {
            if (-not $tmp3) { throw (T 'Выберите папку TMP3 или снимите галочку патча.') }
            foreach ($relative in @('TMP3.exe', 'TMP3\Binaries\Win64\TMP3-Win64-Shipping.exe')) {
                if (-not (Test-Path -LiteralPath (Join-Path $tmp3 $relative) -PathType Leaf)) { throw (T 'В выбранной папке не найдена Trivia Murder Party 3.') }
            }
        }
        $cheat = if ($ui.Cheat.IsChecked) { $ui.CheatPath.Text.Trim() } else { '' }
        if ($ui.Cheat.IsChecked -and -not $cheat) { throw (T 'Укажите папку с играми для читов или снимите галочку.') }
        if ($cheat -and -not (Test-Path -LiteralPath $cheat -PathType Container)) { throw (T 'Папка с играми для читов не найдена.') }
        $script:running = $true
        $ui.Language.IsEnabled = $false
        $ui.Settings.IsEnabled = $false
        $ui.Download.IsEnabled = $false
        $ui.Download.Content = (T 'Скачиваем…')
        $ui.Details.Visibility = 'Visible'
        $ui.Progress.Visibility = 'Visible'
        if ($Latest) { Set-Status (T 'Проверяем последний Release и скачиваем LocalBox…') }
        else { Set-Status (T 'Скачиваем и настраиваем LocalBox…') }
        $window.Dispatcher.Invoke([Action]{}, [Windows.Threading.DispatcherPriority]::Render)
        New-Item -ItemType Directory -Force -Path $work | Out-Null
        $options = Join-Path $work 'options.ini'
        $lines = @('[setup]', "language=$env:LOCALBOX_LANGUAGE", "runtime=$runtime", "tts=$tts", ('voices=' + ($voices -join ',')), "game=$game", "tmp3_game=$tmp3", "cheat_content=$cheat", ('dodo=' + [int][bool]$ui.Dodo.IsChecked), ('trust=' + [int][bool]$ui.Trust.IsChecked))
        [IO.File]::WriteAllLines($options, $lines, [Text.Encoding]::Unicode)
        $script:stdout = Join-Path $work 'stdout.log'
        $script:stderr = Join-Path $work 'stderr.log'
        $script:logText = ''
        $ui.Log.Clear()
        # Windows paths cannot contain a quote; quote every path independently for powershell.exe.
        $arguments = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $Source 'installer\windows-install.ps1'), '-Source', $Source, '-Root', $target, '-OptionsFile', $options)
        if ($Latest) { $arguments += '-Latest' }
        $script:process = Start-LocalBoxProcess -File (Join-Path $PSHOME 'powershell.exe') -Arguments $arguments -Stdout $script:stdout -Stderr $script:stderr
        $script:downloadTarget = $target
    } catch {
        $script:running = $false
        $ui.Language.IsEnabled = $true
        $ui.Settings.IsEnabled = $true
        $ui.Download.IsEnabled = $true
        $ui.Download.Content = (T 'Скачать')
        $ui.Progress.Visibility = 'Hidden'
        Set-Status ((T 'Не получилось скачать: ') + $_.Exception.Message) 'Error'
    }
}

function Read-Progress {
    if (-not $script:process) { return }
    $script:process.Process.Refresh()
    $finished = $script:process.Process.HasExited
    $code = $null
    $completionError = ''
    if ($finished) {
        try { $code = Complete-LocalBoxProcess $script:process }
        catch { $completionError = ("`r`n" + (T 'Не удалось прочитать результат установки: ')) + $_.Exception.Message; $code = -1 }
        $script:process = $null
    }
    $text = ''
    foreach ($file in @($script:stdout, $script:stderr)) {
        if (Test-Path -LiteralPath $file) {
            try {
                $stream = [IO.FileStream]::new($file, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
                $reader = [IO.StreamReader]::new($stream, [Text.Encoding]::UTF8, $true)
                try { $text += $reader.ReadToEnd() + "`r`n" }
                finally { $reader.Dispose() }
            } catch [IO.IOException] { }
        }
    }
    $text += $completionError
    if ($text -ne $script:logText) {
        $script:logText = $text
        $ui.Log.Text = $text
        $ui.Log.ScrollToEnd()
    }
    if (-not $finished) { return }
    $script:running = $false
    $ui.Progress.Visibility = 'Hidden'
    $ui.Download.IsEnabled = $true
    if ($code -eq 0) {
        $script:installed = $script:downloadTarget
        Set-Status (T 'Готово. Можно открыть LocalBox.') 'Success'
        $ui.Download.Content = (T 'Открыть LocalBox')
        try {
            $shell = New-Object -ComObject WScript.Shell
            $menu = Join-Path ([Environment]::GetFolderPath('Programs')) 'LocalBox'
            New-Item -ItemType Directory -Force -Path $menu | Out-Null
            foreach ($shortcutPath in @((Join-Path $menu 'LocalBox.lnk'), (Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) 'LocalBox.lnk'))) {
                $shortcut = $shell.CreateShortcut($shortcutPath)
                $shortcut.TargetPath = Join-Path $script:installed 'start-server.bat'
                $shortcut.WorkingDirectory = $script:installed
                $shortcut.Save()
            }
        } catch { $ui.Log.AppendText(("`r`n" + (T 'Не удалось добавить ярлык: ')) + $_.Exception.Message) }
    } else {
        $ui.Settings.IsEnabled = $true
        $ui.Language.IsEnabled = $true
        $ui.Download.Content = (T 'Скачать')
        Set-Status ((T 'Установка не завершена (код {0}). Подробности — в журнале.' -Values @(($code)))) 'Error'
        Show-SetupLog
    }
}

$ui.AppPath.Add_TextChanged({
    try {
        $next = Join-Path $ui.AppPath.Text 'runtime'
        if ($ui.RuntimePath.Text -eq $script:defaultRuntime) { $ui.RuntimePath.Text = $next }
        $script:defaultRuntime = $next
        Load-GamePaths
    } catch { }
})
$ui.AppBrowse.Add_Click({ Browse-Folder $ui.AppPath })
$ui.RuntimeBrowse.Add_Click({ Browse-Folder $ui.RuntimePath })
$ui.Tmp3Browse.Add_Click({ Browse-Folder $ui.Tmp3Path })
$ui.Tmp3.Add_Checked({ Update-Options })
$ui.Tmp3.Add_Unchecked({ Update-Options })
$ui.GameBrowse.Add_Click({ Browse-Folder $ui.GamePath })
$ui.CheatBrowse.Add_Click({ Browse-Folder $ui.CheatPath })
$ui.Cheat.Add_Checked({ Update-Options })
$ui.Cheat.Add_Unchecked({ Update-Options })
$ui.Tts.Add_SelectionChanged({ Update-Options })
$ui.Dodo.Add_Checked({ Update-Options })
$ui.Dodo.Add_Unchecked({ Update-Options })
$ui.Download.Add_Click({ Start-Download })
$window.Add_Closing({
    param($sender, $eventArgs)
    if ($script:running) { $eventArgs.Cancel = $true; Set-Status (T 'Скачивание ещё идёт. Дождитесь окончания.') }
})
$themeTimer = New-Object Windows.Threading.DispatcherTimer
$themeTimer.Interval = [TimeSpan]::FromSeconds(2)
$themeTimer.Add_Tick({ Update-Theme })
$progressTimer = New-Object Windows.Threading.DispatcherTimer
$progressTimer.Interval = [TimeSpan]::FromMilliseconds(300)
$progressTimer.Add_Tick({
    try { Read-Progress }
    catch { $ui.Log.AppendText("`r`n" + $_.Exception.Message); Show-SetupLog }
})
$window.Add_SourceInitialized({ $script:themeKey = ''; Update-Theme; Fit-SetupScreen })
$window.Add_LocationChanged({ Fit-SetupScreen })
Load-GamePaths
Register-LocalizedControls $window
$ui.Language.SelectedIndex = if ($env:LOCALBOX_LANGUAGE -eq 'ru') { 0 } else { 1 }
$ui.Language.Add_SelectionChanged({ Apply-SetupLanguage })
Apply-SetupLanguage
Update-Options
Update-Theme
$themeTimer.Start()
$progressTimer.Start()
try { [void]$window.ShowDialog() }
finally {
    $script:closing = $true
    $logWindow.Close()
    $themeTimer.Stop()
    $progressTimer.Stop()
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}
