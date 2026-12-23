      INTEGER*4 FUNCTION PRINTER()
      INTEGER*1 COUNTER
      COUNTER = 0
    1 IF (COUNTER .EQ. 5) THEN
        GOTO 10
      ENDIF
      PRINT *, "here is ", COUNTER
      GOTO 1
10    PRINTER = 1
      RETURN
      END
