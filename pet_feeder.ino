#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <RtcDS1302.h>
#include <Servo.h>

// LCD setup
LiquidCrystal_I2C lcd(0x27, 16, 2);

// RTC setup (DS1302)
ThreeWire myWire(7, 6, 8);   // DAT=7, CLK=6, RST=8
RtcDS1302<ThreeWire> Rtc(myWire);

// Servo motor setup
Servo feederServo;
const int servoPin = 53;

// Button pins
const int btnHour = 2;
const int btnMinute = 3;
const int btnToggle = 4;
const int btnFeedNow = 9;    // Manual feed button
const int btnFeedSelect = 10; // Select feeding time

// Optional buzzer for notifications
const int buzzer = 5;

// Feeding schedule structure
struct FeedingTime {
  int hour;
  int minute;
  bool enabled;
  bool fed;           // Tracks if already fed today at this time
  String mealType;
  int portionSize;    // Servo rotation angle (90-180 degrees)
};

// Three feeding times
FeedingTime feedings[3] = {
  {7, 0, true, false, "Breakfast", 120},   // 7:00 AM
  {13, 0, true, false, "Lunch", 90},       // 1:00 PM  
  {19, 0, true, false, "Dinner", 120}      // 7:00 PM
};

int currentFeedingIndex = 0;  // Currently selected feeding time
int lastFedDay = -1;          // Track day to reset feeding status

// Display modes
enum DisplayMode {
  TIME_MODE,
  SET_FEEDING_MODE,
  VIEW_SCHEDULE_MODE,
  FEEDING_MODE
};
DisplayMode currentMode = TIME_MODE;
unsigned long lastModeChange = 0;
int viewFeedingIndex = 0;

// Button debouncing
unsigned long lastButtonPress = 0;
const unsigned long debounceDelay = 200;

// Feeding mechanism timing
const int servoClosedPosition = 0;    // Servo closed position
const int feedingDuration = 3000;     // How long to keep servo open (3 seconds)

void setup() {
  Serial.begin(9600);
  
  lcd.init();
  lcd.backlight();
  Rtc.Begin();
  
  // Servo setup
  feederServo.attach(servoPin);
  feederServo.write(servoClosedPosition); // Start in closed position
  
  // Button inputs with pullups
  pinMode(btnHour, INPUT_PULLUP);
  pinMode(btnMinute, INPUT_PULLUP);
  pinMode(btnToggle, INPUT_PULLUP);
  pinMode(btnFeedNow, INPUT_PULLUP);
  pinMode(btnFeedSelect, INPUT_PULLUP);
  pinMode(buzzer, OUTPUT);
  digitalWrite(buzzer, LOW);
  
  // Display startup message
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Smart Pet Feeder");
  lcd.setCursor(0, 1);
  lcd.print("Initializing...");
  delay(2000);
  
  // Test servo movement
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Testing feeder..");
  testServo();
  delay(1000);
  
  // --- Uncomment below once to set RTC time ---
   RtcDateTime compiled = RtcDateTime(__DATE__, __TIME__);
   Rtc.SetDateTime(compiled);
  
  Serial.println("Smart Pet Feeder Ready!");
  Serial.println("Buttons: Hour(2), Min(3), Toggle(4), FeedNow(9), Select(10)");
  printFeedingSchedule();
  
  lcd.clear();
}

void loop() {
  // Check RTC validity
  if (!Rtc.IsDateTimeValid()) {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("RTC ERROR!");
    lcd.setCursor(0, 1);
    lcd.print("Check wiring");
    delay(1000);
    return;
  }
  
  RtcDateTime now = Rtc.GetDateTime();
  
  // Reset daily feeding status at midnight
  if (now.Day() != lastFedDay) {
    resetDailyFeeding();
    lastFedDay = now.Day();
  }
  
  // Handle button presses
  handleButtons();
  
  // Check feeding times
  checkFeedingTimes(now);
  
  // Update display based on current mode
  switch (currentMode) {
    case TIME_MODE:
      displayTimeMode(now);
      break;
    case SET_FEEDING_MODE:
      displaySetFeedingMode();
      break;
    case VIEW_SCHEDULE_MODE:
      displayViewScheduleMode();
      break;
    case FEEDING_MODE:
      // Display handled in feeding function
      break;
  }
  
  // Auto-return to time mode after 15 seconds
  if (currentMode != TIME_MODE && currentMode != FEEDING_MODE && 
      (millis() - lastModeChange > 15000)) {
    currentMode = TIME_MODE;
    lcd.clear();
  }
  
  delay(100);
}

void handleButtons() {
  unsigned long currentTime = millis();
  
  if (currentTime - lastButtonPress < debounceDelay) {
    return;
  }
  
  // Feed Select button - cycle through feeding times or modes
  if (digitalRead(btnFeedSelect) == LOW) {
    lastButtonPress = currentTime;
    
    if (currentMode == TIME_MODE) {
      currentMode = VIEW_SCHEDULE_MODE;
      viewFeedingIndex = 0;
      lastModeChange = currentTime;
      lcd.clear();
    } else if (currentMode == VIEW_SCHEDULE_MODE) {
      viewFeedingIndex = (viewFeedingIndex + 1) % 3;
    } else if (currentMode == SET_FEEDING_MODE) {
      currentFeedingIndex = (currentFeedingIndex + 1) % 3;
    }
    
    Serial.print("Selected feeding time: ");
    Serial.println(currentFeedingIndex + 1);
  }
  
  // Hour button - increment hour or enter set mode
  if (digitalRead(btnHour) == LOW) {
    lastButtonPress = currentTime;
    
    if (currentMode == TIME_MODE || currentMode == VIEW_SCHEDULE_MODE) {
      currentMode = SET_FEEDING_MODE;
      lastModeChange = currentTime;
      lcd.clear();
    } else if (currentMode == SET_FEEDING_MODE) {
      feedings[currentFeedingIndex].hour = (feedings[currentFeedingIndex].hour + 1) % 24;
      Serial.print("Feeding ");
      Serial.print(currentFeedingIndex + 1);
      Serial.print(" hour set to: ");
      Serial.println(feedings[currentFeedingIndex].hour);
    }
  }
  
  // Minute button - increment minute (only in set mode)
  if (digitalRead(btnMinute) == LOW && currentMode == SET_FEEDING_MODE) {
    lastButtonPress = currentTime;
    feedings[currentFeedingIndex].minute = (feedings[currentFeedingIndex].minute + 1) % 60;
    Serial.print("Feeding ");
    Serial.print(currentFeedingIndex + 1);
    Serial.print(" minute set to: ");
    Serial.println(feedings[currentFeedingIndex].minute);
  }
  
  // Toggle button - enable/disable feeding time
  if (digitalRead(btnToggle) == LOW) {
    lastButtonPress = currentTime;
    
    int feedingToToggle = currentFeedingIndex;
    if (currentMode == VIEW_SCHEDULE_MODE) {
      feedingToToggle = viewFeedingIndex;
    }
    
    feedings[feedingToToggle].enabled = !feedings[feedingToToggle].enabled;
    feedings[feedingToToggle].fed = false; // Reset feeding status
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print(feedings[feedingToToggle].mealType);
    lcd.setCursor(0, 1);
    lcd.print(feedings[feedingToToggle].enabled ? "ENABLED" : "DISABLED");
    delay(1500);
    lcd.clear();
    
    Serial.print("Feeding ");
    Serial.print(feedingToToggle + 1);
    Serial.print(" (");
    Serial.print(feedings[feedingToToggle].mealType);
    Serial.print(") ");
    Serial.println(feedings[feedingToToggle].enabled ? "ENABLED" : "DISABLED");
  }
  
  // Feed Now button - manual feeding
  if (digitalRead(btnFeedNow) == LOW) {
    lastButtonPress = currentTime;
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Manual Feeding...");
    
    Serial.println("Manual feeding initiated");
    dispenseFood(feedings[currentFeedingIndex].portionSize);
    
    delay(1000);
    lcd.clear();
  }
}

void checkFeedingTimes(RtcDateTime now) {
  for (int i = 0; i < 3; i++) {
    // Check if it's time to feed and haven't fed yet today
    if (feedings[i].enabled && !feedings[i].fed && 
        now.Hour() == feedings[i].hour && now.Minute() == feedings[i].minute && 
        now.Second() >= 0 && now.Second() <= 2) { // 3-second window to trigger
      
      feedings[i].fed = true; // Mark as fed for today
      currentMode = FEEDING_MODE;
      
      Serial.print("FEEDING TIME: ");
      Serial.print(feedings[i].mealType);
      Serial.print(" at ");
      print2digits(now.Hour());
      Serial.print(":");
      print2digits(now.Minute());
      Serial.println();
      
      executeFeedingSequence(i);
    }
  }
}

void executeFeedingSequence(int feedingIndex) {
  // Show feeding message
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("FEEDING TIME!");
  lcd.setCursor(0, 1);
  lcd.print(feedings[feedingIndex].mealType);
  
  // Sound notification
  for (int i = 0; i < 3; i++) {
    digitalWrite(buzzer, HIGH);
    delay(200);
    digitalWrite(buzzer, LOW);
    delay(200);
  }
  
  delay(1000);
  
  // Dispense food
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Dispensing food..");
  lcd.setCursor(0, 1);
  lcd.print("Portion: ");
  lcd.print(feedings[feedingIndex].portionSize);
  lcd.print(" deg");
  
  dispenseFood(feedings[feedingIndex].portionSize);
  
  // Completion message
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Feeding complete!");
  lcd.setCursor(0, 1);
  lcd.print("Enjoy your meal!");
  
  // Final notification beep
  digitalWrite(buzzer, HIGH);
  delay(500);
  digitalWrite(buzzer, LOW);
  
  delay(3000);
  
  // Return to normal mode
  currentMode = TIME_MODE;
  lcd.clear();
  
  Serial.print("Feeding complete: ");
  Serial.println(feedings[feedingIndex].mealType);
}

void dispenseFood(int angle) {
  Serial.print("Opening feeder to ");
  Serial.print(angle);
  Serial.println(" degrees");
  
  // Open feeder
  feederServo.write(angle);
  delay(feedingDuration); // Keep open for 3 seconds
  
  // Close feeder
  feederServo.write(servoClosedPosition);
  delay(500); // Allow servo to reach position
  
  Serial.println("Feeder closed");
}

void testServo() {
  Serial.println("Testing servo movement...");
  
  // Open test
  feederServo.write(90);
  delay(1000);
  
  // Close test
  feederServo.write(servoClosedPosition);
  delay(1000);
  
  Serial.println("Servo test complete");
}

void displayTimeMode(RtcDateTime now) {
  // Display current time
  lcd.setCursor(0, 0);
  lcd.print("Time: ");
  print2digits(now.Hour());
  lcd.print(":");
  print2digits(now.Minute());
  lcd.print(":");
  print2digits(now.Second());
  
  // Display date
  lcd.setCursor(0, 1);
  print2digits(now.Day());
  lcd.print("/");
  print2digits(now.Month());
  lcd.print("/");
  lcd.print(now.Year());
  
  // Show active feedings count
  int activeCount = 0;
  int fedToday = 0;
  for (int i = 0; i < 3; i++) {
    if (feedings[i].enabled) activeCount++;
    if (feedings[i].fed) fedToday++;
  }
  
  lcd.setCursor(14, 0);
  lcd.print("F");
  lcd.print(activeCount);
  
  // Show fed count
  lcd.setCursor(13, 1);
  lcd.print("Fed");
  lcd.print(fedToday);
}

void displaySetFeedingMode() {
  lcd.setCursor(0, 0);
  lcd.print("SET FEED ");
  lcd.print(currentFeedingIndex + 1);
  lcd.print(":");
  lcd.print(feedings[currentFeedingIndex].mealType.substring(0, 4));
  
  lcd.setCursor(0, 1);
  lcd.print("Time: ");
  print2digits(feedings[currentFeedingIndex].hour);
  lcd.print(":");
  print2digits(feedings[currentFeedingIndex].minute);
  
  // Show if enabled
  lcd.setCursor(13, 1);
  if (feedings[currentFeedingIndex].enabled) {
    lcd.print("ON");
  } else {
    lcd.print("OFF");
  }
  
  // Blinking cursor
  if ((millis() / 500) % 2 == 0) {
    lcd.setCursor(15, 0);
    lcd.print("*");
  }
}

void displayViewScheduleMode() {
  lcd.setCursor(0, 0);
  lcd.print(feedings[viewFeedingIndex].mealType);
  lcd.print(": ");
  print2digits(feedings[viewFeedingIndex].hour);
  lcd.print(":");
  print2digits(feedings[viewFeedingIndex].minute);
  
  lcd.setCursor(0, 1);
  // Show status
  if (feedings[viewFeedingIndex].enabled) {
    if (feedings[viewFeedingIndex].fed) {
      lcd.print("FED TODAY");
    } else {
      lcd.print("SCHEDULED");
    }
  } else {
    lcd.print("DISABLED");
  }
  
  // Show portion size
  lcd.setCursor(10, 1);
  lcd.print("P:");
  lcd.print(feedings[viewFeedingIndex].portionSize);
}

void resetDailyFeeding() {
  for (int i = 0; i < 3; i++) {
    feedings[i].fed = false;
  }
  Serial.println("Daily feeding status reset - new day started");
}

// Helper function for leading zero
void print2digits(int number) {
  if (number < 10) lcd.print("0");
  lcd.print(number);
}

void printFeedingSchedule() {
  Serial.println("\n=== FEEDING SCHEDULE ===");
  for (int i = 0; i < 3; i++) {
    Serial.print("Feeding ");
    Serial.print(i + 1);
    Serial.print(" (");
    Serial.print(feedings[i].mealType);
    Serial.print("): ");
    print2digits(feedings[i].hour);
    Serial.print(":");
    print2digits(feedings[i].minute);
    Serial.print(" - Portion: ");
    Serial.print(feedings[i].portionSize);
    Serial.print("° - ");
    
    if (feedings[i].enabled) {
      if (feedings[i].fed) {
        Serial.println("FED TODAY");
      } else {
        Serial.println("SCHEDULED");
      }
    } else {
      Serial.println("DISABLED");
    }
  }
  Serial.println("========================\n");
}

// Additional functions for portion control
void adjustPortionSize() {
  // This function can be called to adjust portion sizes
  // You can add buttons or modify this as needed
  if (currentMode == SET_FEEDING_MODE) {
    // Could add portion size adjustment here
    // feedings[currentFeedingIndex].portionSize = newSize;
  }
}
