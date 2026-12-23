      INTEGER*8 FUNCTION FIB(val)
      INTEGER*8 val
      INTEGER*8 A, B
      if (val .LT. 1) THEN
      FIB = 0
      ELSE IF (val .EQ. 1) THEN
      FIB = 1
      ELSE IF (val .EQ. 2) THEN
      FIB = 1
      ELSE
      A = FIB(val - 1)
      B = FIB(val - 2)
      FIB = A + B
      ENDIF
      RETURN
      END

