      SUBROUTINE UNREAL1(code, input1, input2, RET)
      INTEGER*4 code, input1, input2
      INTEGER*4 RET
      RET = input1 + input2
      IF (code .EQ. 1) RET = input1 * input2
      RETURN
      END
      SUBROUTINE CALLER()
      INTEGER*4 R
      CALL UNREAL1(2, 100, 10, R)
      PRINT *, "result=", R
      RETURN
      END

